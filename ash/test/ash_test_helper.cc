// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/ash_test_helper.h"

#include <algorithm>

#include "ash/accelerators/accelerator_controller_impl.h"
#include "ash/accelerometer/accelerometer_reader.h"
#include "ash/ambient/test/ambient_ash_test_helper.h"
#include "ash/app_list/test/app_list_test_helper.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_switches.h"
#include "ash/display/display_configuration_controller_test_api.h"
#include "ash/display/screen_ash.h"
#include "ash/display/window_tree_host_manager.h"
#include "ash/host/ash_window_tree_host.h"
#include "ash/keyboard/keyboard_controller_impl.h"
#include "ash/keyboard/test_keyboard_ui.h"
#include "ash/public/cpp/test/test_keyboard_controller_observer.h"
#include "ash/public/cpp/test/test_new_window_delegate.h"
#include "ash/public/cpp/test/test_system_tray_client.h"
#include "ash/quick_pair/common/fake_quick_pair_browser_delegate.h"
#include "ash/quick_pair/keyed_service/fake_quick_pair_mediator_factory.h"
#include "ash/session/session_controller_impl.h"
#include "ash/session/test_pref_service_provider.h"
#include "ash/session/test_session_controller_client.h"
#include "ash/shelf/shelf_test_util.h"
#include "ash/shell.h"
#include "ash/shell_init_params.h"
#include "ash/style/dark_light_mode_controller_impl.h"
#include "ash/system/geolocation/test_geolocation_url_loader_factory.h"
#include "ash/system/model/system_tray_model.h"
#include "ash/system/notification_center/notification_grouping_controller.h"
#include "ash/system/notification_center/session_state_notification_blocker.h"
#include "ash/system/screen_layout_observer.h"
#include "ash/test/ash_test_views_delegate.h"
#include "ash/test/login_info.h"
#include "ash/test/pixel/ash_pixel_test_helper.h"
#include "ash/test/toplevel_window.h"
#include "ash/test_shell_delegate.h"
#include "ash/wallpaper/test_wallpaper_controller_client.h"
#include "ash/wallpaper/wallpaper_controller_impl.h"
#include "ash/wm/desks/templates/saved_desk_test_helper.h"
#include "ash/wm/overview/overview_controller.h"
#include "ash/wm/tablet_mode/tablet_mode_controller.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/system/sys_info.h"
#include "base/system/system_monitor.h"
#include "base/test/scoped_command_line.h"
#include "chromeos/ash/components/audio/cras_audio_handler.h"
#include "chromeos/ash/components/dbus/audio/cras_audio_client.h"
#include "chromeos/ash/components/dbus/dlcservice/dlcservice_client.h"
#include "chromeos/ash/components/dbus/dlcservice/fake_dlcservice_client.h"
#include "chromeos/ash/components/dbus/rgbkbd/rgbkbd_client.h"
#include "chromeos/ash/components/dbus/typecd/typecd_client.h"
#include "chromeos/ash/components/favicon/fake_favicon_service_provider.h"
#include "chromeos/ash/components/fwupd/fake_fwupd_download_client.h"
#include "chromeos/ash/components/geolocation/cached_location_provider.h"
#include "chromeos/ash/components/geolocation/live_location_provider.h"
#include "chromeos/ash/components/geolocation/location_fetcher.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/sync/fake_sync_service_provider.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/ash/services/bluetooth_config/in_process_instance.h"
#include "chromeos/ash/services/bluetooth_config/scoped_bluetooth_config_test_helper.h"
#include "chromeos/ash/services/hotspot_config/public/cpp/cros_hotspot_config_test_helper.h"
#include "chromeos/constants/chromeos_features.h"
#include "chromeos/dbus/power/power_policy_controller.h"
#include "chromeos/ui/frame/multitask_menu/multitask_menu_nudge_controller.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/fake_session_manager_delegate.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_names.h"
#include "components/user_manager/user_type.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/dbus/bluez_dbus_manager.h"
#include "device/bluetooth/floss/floss_dbus_manager.h"
#include "device/bluetooth/floss/floss_features.h"
#include "google_apis/gaia/gaia_id.h"
#include "ui/aura/test/test_windows.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/ime/ash/mock_input_method_manager_impl.h"
#include "ui/base/ime/ash/scoped_input_method_manager_for_testing.h"
#include "ui/color/color_provider_manager.h"
#include "ui/display/display_switches.h"
#include "ui/display/manager/display_manager.h"
#include "ui/display/manager/test/fake_display_delegate.h"
#include "ui/display/manager/util/display_manager_test_util.h"
#include "ui/display/test/display_manager_test_api.h"
#include "ui/display/util/display_util.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/gfx/geometry/point.h"
#include "ui/platform_window/common/platform_window_defaults.h"
#include "ui/views/test/widget_test.h"
#include "ui/wm/core/cursor_manager.h"

namespace ash {

namespace {
std::unique_ptr<views::TestViewsDelegate> MakeTestViewsDelegate() {
  return std::make_unique<AshTestViewsDelegate>();
}
}  // namespace

// static
std::vector<LoginInfo> AshTestHelper::InitParams::DefaultUsers() {
  std::vector<LoginInfo> users;
  users.push_back({.account_id = AccountId::FromUserEmailGaiaId(
                       "user0@tray", GaiaId("fake-gaia-id-user0"))});
  return users;
}

class AshTestHelper::BluezDBusManagerInitializer {
 public:
  BluezDBusManagerInitializer() { bluez::BluezDBusManager::InitializeFake(); }
  ~BluezDBusManagerInitializer() {
    device::BluetoothAdapterFactory::Shutdown();
    bluez::BluezDBusManager::Shutdown();
  }
};

class AshTestHelper::FlossDBusManagerInitializer {
 public:
  FlossDBusManagerInitializer() { floss::FlossDBusManager::InitializeFake(); }
  ~FlossDBusManagerInitializer() {
    device::BluetoothAdapterFactory::Shutdown();
    floss::FlossDBusManager::Shutdown();
  }
};

class AshTestHelper::PowerPolicyControllerInitializer {
 public:
  PowerPolicyControllerInitializer() {
    chromeos::PowerPolicyController::Initialize(
        chromeos::PowerManagerClient::Get());
  }
  ~PowerPolicyControllerInitializer() {
    chromeos::PowerPolicyController::Shutdown();
  }
};

class AshTestHelper::ScopedInputMethodManagerHolder {
 public:
  input_method::MockInputMethodManagerImpl* get() { return manager_.get(); }

 private:
  input_method::ScopedInputMethodManagerForTesting<
      input_method::MockInputMethodManagerImpl>
      manager_;
};

AshTestHelper::AshTestHelper() = default;

AshTestHelper::~AshTestHelper() {
  CHECK(!is_set_up_);

  if (destroy_screen_) {
    // Ensure the next test starts with a null display::Screen.  This must be
    // done here instead of in TearDown() since some code test access to the
    // Screen after the shell shuts down (which they use TearDown() to trigger).
    ScreenAsh::DeleteScreenForShutdown();
  }
}

void AshTestHelper::TearDown() {
  CHECK(is_set_up_);
  is_set_up_ = false;

  // --------------------------------------------------------------------------
  // Phase 1: Pre-Shell Teardown: Disconnect Clients and Observers from Shell
  // Corresponds to ChromeBrowserMainExtraPartsAsh::PostMainMessageLoopRun()
  // before ash_shell_init_.reset().
  // --------------------------------------------------------------------------
  fwupd_download_client_.reset();

  // SavedDeskTestHelper must be shut down before Shell is deleted so that it
  // can unregister its models from the Shell's TestSavedDeskDelegate.
  // Note on non-reverse order: While saved_desk_test_helper_ was constructed
  // in Phase 4 of SetUp, we call Shutdown() here before Shell::DeleteInstance()
  // but defer destruction of the helper instance itself until Phase 3 below,
  // matching production where DesksClient outlives AshShellInit.
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  if (saved_desk_test_helper_) {
    saved_desk_test_helper_->Shutdown();
  }

  // AppListTestHelper, AmbientAshTestHelper, clients and observers hold
  // references/observers to controllers owned by Shell and must be reset before
  // Shell is destroyed.
  // Note on non-reverse order: Objects like ambient_ash_test_helper_ and
  // new_window_delegate_ were created in Phase 2 before Shell, but are reset
  // before Shell destruction to prevent dangling references during
  // Shell::DeleteInstance().
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  app_list_test_helper_.reset();
  ambient_ash_test_helper_.reset();
  if (Shell::HasInstance()) {
    if (Shell::Get()->wallpaper_controller()) {
      Shell::Get()->wallpaper_controller()->SetClient(nullptr);
    }
    if (Shell::Get()->system_tray_model()) {
      Shell::Get()->system_tray_model()->SetClient(nullptr);
    }
  }

  system_tray_client_.reset();
  session_controller_client_.reset();
  wallpaper_controller_client_.reset();
  new_window_delegate_.reset();
  test_keyboard_controller_observer_.reset();

  // Stop event dispatch like we do in ChromeBrowserMainExtraPartsAsh.
  Shell::Get()->ShutdownEventDispatch();

  views::test::WidgetTest::SetRootWindowProvider(base::NullCallback());

  // --------------------------------------------------------------------------
  // Phase 2: Shell Destruction
  // Corresponds to ash_shell_init_.reset() in
  // ChromeBrowserMainExtraPartsAsh::PostMainMessageLoopRun().
  // --------------------------------------------------------------------------
  // Shell::DeleteInstance() invokes Shell::~Shell(), which destroys all
  // controllers and replaces ScreenAsh with ScreenForShutdown.
  Shell::DeleteInstance();

  // Suspend the tear down until all resources are returned via
  // CompositorFrameSinkClient::ReclaimResources()
  base::RunLoop().RunUntilIdle();

  // --------------------------------------------------------------------------
  // Phase 3: Post-Shell Subsystems & DBus Teardown
  // Corresponds to PostMainMessageLoopRun() / PostDestroyThreads() in
  // ChromeBrowserMainPartsAsh and BrowserProcessPlatformPart.
  // --------------------------------------------------------------------------
  saved_desk_test_helper_.reset();
  quick_pair_browser_delegate_.reset();
  // Note on non-reverse order: prefs_provider_ was created in Phase 4 after
  // Shell, but is destroyed here in Phase 3 after Shell because Shell and its
  // sub-controllers may access PrefService during their destruction.
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  prefs_provider_.reset();

  // Uninstall the SyncServiceProvider now that no //ash consumer remains, and
  // while any SyncService a test registered with it is still alive.
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  sync_service_provider_.reset();
  // Uninstall the FaviconServiceProvider while any FaviconService a test
  // registered with it is still alive.
  favicon_service_provider_.reset();

  cros_hotspot_config_test_helper_.reset();
  scoped_bluetooth_config_test_helper_.reset();
  test_views_delegate_.reset();
  dlc_service_client_.reset();

  LoginState::Shutdown();
  TypecdClient::Shutdown();

  if (create_global_cras_audio_handler_) {
    CrasAudioHandler::Shutdown();
    CrasAudioClient::Shutdown();
  }

  // The PowerPolicyController holds a pointer to the PowerManagementClient, so
  // shut the controller down first.
  power_policy_controller_initializer_.reset();
  chromeos::PowerManagerClient::Shutdown();
  RgbkbdClient::Shutdown();

  floss_dbus_manager_initializer_.reset();
  bluez_dbus_manager_initializer_.reset();

  SystemLocationProvider::DestroyForTesting();

  TabletModeController::SetUseScreenshotForTest(true);

  if (post_subsystems_teardown_callback_) {
    std::move(post_subsystems_teardown_callback_).Run();
  }

  // --------------------------------------------------------------------------
  // Phase 4: Low-Level / Environment Teardown
  // Corresponds to ChromeBrowserMainPartsAsh::PostDestroyThreads().
  // --------------------------------------------------------------------------
  // In production, SessionManager is destroyed in PostDestroyThreads() after
  // ProfileManager and Profiles are destroyed in
  // BrowserProcessImpl::StartTearDown().
  // By invoking `post_subsystems_teardown_callback_` at the end of Phase 3
  // above, test harnesses are able to destroy ProfileManager / Profiles before
  // session_manager_ is reset here, preserving production destruction order.
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  session_manager_.reset();
  user_session_test_environment_.reset();
  system_monitor_.reset();
  statistics_provider_.reset();
  command_line_.reset();

  NotificationGroupingController::ResetGroupIdMapForTesting();

  // Purge ColorProviderManager between tests so that we don't accumulate
  // ColorProviderInitializers. crbug.com/1349232.
  ui::ColorProviderManager::ResetForTesting();

  // Destroying it also tears it down.
  aura_test_helper_.reset();

  // Cleanup the global state for InputMethodManager, but only if
  // it was setup by this test helper. This allows tests to implement
  // their own override, and in that case we shouldn't call Shutdown
  // otherwise the global state will be deleted twice.
  // Note on non-reverse order: Kept alive through AuraTestHelper::TearDown()
  // because window/Aura teardown may trigger IME-related cleanups.
  // TODO(crbug.com/332481586): Revisit teardown ordering.
  scoped_input_method_manager_.reset();

  // Tests can mark a display internal; clear that again so later tests in this
  // process do not see a stale internal display. SetUp() clears it too, but
  // only helps fixtures that go on to create an AshTestHelper.
  display::SetInternalDisplayIds({});
}

aura::Window* AshTestHelper::GetContext() {
  aura::Window* root_window = Shell::GetRootWindowForNewWindows();
  if (!root_window) {
    root_window = Shell::GetPrimaryRootWindow();
  }
  DCHECK(root_window);
  return root_window;
}

aura::WindowTreeHost* AshTestHelper::GetHost() {
  auto* manager = Shell::Get()->window_tree_host_manager();
  const int64_t id = manager->GetPrimaryDisplayId();
  return manager->GetAshWindowTreeHostForDisplayId(id)->AsWindowTreeHost();
}

void AshTestHelper::SetUp(InitParams init_params) {
  CHECK(!is_set_up_);
  is_set_up_ = true;
  CHECK(init_params.local_state) << "LocalState must be given";

  // --------------------------------------------------------------------------
  // Phase 1: Low-Level / Environment Setup
  // Corresponds to ChromeBrowserMainPartsAsh::PreEarlyInitialization() and
  // general test environment setup.
  // --------------------------------------------------------------------------
  aura_test_helper_.emplace(init_params.context_factory);

  command_line_ = std::make_unique<base::test::ScopedCommandLine>();
  statistics_provider_ =
      std::make_unique<system::ScopedFakeStatisticsProvider>();
  system_monitor_ = std::make_unique<base::SystemMonitor>();

  // TODO(jamescook): Can we do this without changing command line?
  // Use the origin (1,1) so that it doesn't overlap with the native mouse
  // cursor.
  if (!base::SysInfo::IsRunningOnChromeOS() &&
      !command_line_->GetProcessCommandLine()->HasSwitch(
          ::switches::kHostWindowBounds)) {
    // TODO(oshima): Disable native events instead of adding offset.
    command_line_->GetProcessCommandLine()->AppendSwitchASCII(
        ::switches::kHostWindowBounds, "10+10-800x600");
  }

  TabletModeController::SetUseScreenshotForTest(false);

  display::ResetDisplayIdForTest();
  display::SetInternalDisplayIds({});

  // Reset the global state for the cursor manager. This includes the
  // last cursor visibility state, etc.
  wm::CursorManager::ResetCursorVisibilityStateForTest();

  // Clears the saved state so that test doesn't use on the wrong default state.
  shell::ToplevelWindow::ClearSavedStateForTest();

  // --------------------------------------------------------------------------
  // Phase 2: Pre-Create Main Message Loop & Early Services
  // Corresponds to ChromeBrowserMainPartsAsh::PreCreateMainMessageLoop(),
  // PostCreateMainMessageLoop(), and PreCreateThreads().
  // --------------------------------------------------------------------------
  // In production, SessionManager is initialized in PreCreateMainMessageLoop
  // (BrowserProcessPlatformPart::InitializeSessionManager) so that other
  // components can observe it early.
  // Setting up UserManager here is too early compared to the production
  // behavior. There's on-going work to shift the initialization timing of
  // SessionManager and UserManager, so this should be revisited on its
  // completion.
  if (!user_manager::UserManager::IsInitialized() &&
      !session_manager::SessionManager::Get()) {
    user_session_test_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(
            init_params.local_state,
            std::move(init_params.user_session_test_environment_delegate));
  } else {
    // The delegate is only for UserSessionTestEnvironment, which is not
    // created in this case.
    CHECK(!init_params.user_session_test_environment_delegate);
    if (!session_manager::SessionManager::Get()) {
      session_manager_ = std::make_unique<session_manager::SessionManager>(
          std::make_unique<session_manager::FakeSessionManagerDelegate>());
    }
  }

  // Register the users to UserManager. In production, the existing users are
  // loaded from LocalState on UserManager initialization.
  if (!init_params.use_legacy_login && !init_params.users.empty()) {
    CHECK(user_session_test_environment_)
        << "Logging in InitParams::users requires UserSessionTestEnvironment "
           "created by AshTestHelper. Set InitParams::use_legacy_login for "
           "now.";
    users_ = std::move(init_params.users);
    for (const auto& user : users_) {
      CHECK(user.account_id) << "LoginInfo::account_id must be specified";
      if (user.user_type == user_manager::UserType::kGuest) {
        // As in production, a guest user is not registered in advance, but
        // created on login.
        CHECK_EQ(*user.account_id, user_manager::GuestAccountId());
      } else {
        RegisterUser(user);
      }
    }
  }

  // SystemLocationProvider has to be initialized before GeolocationController,
  // which is constructed during Shell::Init().
  if (::chromeos::features::IsCachedLocationProviderEnabled()) {
    auto cached_location_provider = std::make_unique<CachedLocationProvider>(
        std::make_unique<LocationFetcher>(
            base::MakeRefCounted<TestGeolocationUrlLoaderFactory>()));
    // Disable rate limiting in tests so that mock location updates propagate
    // immediately.
    cached_location_provider->SetRateLimitForTesting(base::TimeDelta::Min());
    SystemLocationProvider::Initialize(std::move(cached_location_provider));
  } else {
    SystemLocationProvider::Initialize(std::make_unique<LiveLocationProvider>(
        std::make_unique<LocationFetcher>(
            base::MakeRefCounted<TestGeolocationUrlLoaderFactory>())));
  }

  create_global_cras_audio_handler_ =
      init_params.create_global_cras_audio_handler;
  create_quick_pair_mediator_ = init_params.create_quick_pair_mediator;
  destroy_screen_ = init_params.destroy_screen;
  post_subsystems_teardown_callback_ =
      std::move(init_params.post_subsystems_teardown_callback);

  // Install a SyncServiceProvider so //ash code that resolves a user's
  // SyncService (e.g. wallpaper sync) does not crash on the missing
  // process-wide provider. Tests can register a service per account via
  // sync_service_provider().
  favicon_service_provider_ = std::make_unique<FakeFaviconServiceProvider>();
  sync_service_provider_ = std::make_unique<FakeSyncServiceProvider>();

  if (create_global_cras_audio_handler_) {
    // Create `CrasAudioHandler` for testing since `g_browser_process` is not
    // created in `AshTestBase` tests.
    CrasAudioClient::InitializeFake();
    CrasAudioHandler::InitializeForTesting();
  }

  // This block of objects are conditionally initialized here rather than in the
  // constructor to make it easier for test classes to override them.
  if (!input_method::InputMethodManager::Get()) {
    scoped_input_method_manager_ =
        std::make_unique<ScopedInputMethodManagerHolder>();
  }
  if (floss::features::IsFlossEnabled()) {
    if (!floss::FlossDBusManager::IsInitialized()) {
      floss_dbus_manager_initializer_ =
          std::make_unique<FlossDBusManagerInitializer>();
    }
  } else {
    if (!bluez::BluezDBusManager::IsInitialized()) {
      bluez_dbus_manager_initializer_ =
          std::make_unique<BluezDBusManagerInitializer>();
    }
  }

  if (!RgbkbdClient::Get()) {
    RgbkbdClient::InitializeFake();
  }
  if (!chromeos::PowerManagerClient::Get()) {
    chromeos::PowerManagerClient::InitializeFake();
  }
  if (!chromeos::PowerPolicyController::IsInitialized()) {
    power_policy_controller_initializer_ =
        std::make_unique<PowerPolicyControllerInitializer>();
  }

  if (!TypecdClient::Get()) {
    TypecdClient::InitializeFake();
  }

  if (!NewWindowDelegate::GetInstance()) {
    new_window_delegate_ = std::make_unique<TestNewWindowDelegate>();
  }
  if (!views::ViewsDelegate::GetInstance()) {
    test_views_delegate_ = MakeTestViewsDelegate();
  }
  if (!DlcserviceClient::Get()) {
    dlc_service_client_ = std::make_unique<FakeDlcserviceClient>();
  }

  cros_hotspot_config_test_helper_ =
      std::make_unique<hotspot_config::CrosHotspotConfigTestHelper>(
          /*use_fake_implementation=*/true);

  scoped_bluetooth_config_test_helper_ =
      std::make_unique<bluetooth_config::ScopedBluetoothConfigTestHelper>();

  LoginState::Initialize();

  ambient_ash_test_helper_ = std::make_unique<AmbientAshTestHelper>();
  quick_pair_browser_delegate_ =
      std::make_unique<quick_pair::FakeQuickPairBrowserDelegate>();

  // --------------------------------------------------------------------------
  // Phase 3: Shell Initialization
  // Corresponds to ChromeBrowserMainExtraPartsAsh::PreProfileInit()
  // creating AshShellInit and initializing Shell.
  // --------------------------------------------------------------------------
  ShellInitParams shell_init_params;
  shell_init_params.delegate = std::move(init_params.delegate);
  if (!shell_init_params.delegate) {
    shell_init_params.delegate = std::make_unique<TestShellDelegate>();
  }
  shell_init_params.context_factory = aura_test_helper_->GetContextFactory();
  shell_init_params.local_state = init_params.local_state;
  shell_init_params.keyboard_ui_factory =
      std::make_unique<TestKeyboardUIFactory>();
  if (create_quick_pair_mediator_) {
    shell_init_params.quick_pair_mediator_factory =
        std::make_unique<quick_pair::FakeQuickPairMediatorFactory>();
  }
  shell_init_params.native_display_delegate =
      std::make_unique<display::FakeDisplayDelegate>();
  Shell::CreateInstance(std::move(shell_init_params));
  Shell* shell = Shell::Get();

  views::test::WidgetTest::SetRootWindowProvider(
      base::BindRepeating(&Shell::GetAllRootWindows));

  chromeos::MultitaskMenuNudgeController::SetSuppressNudgeForTesting(true);

  // --------------------------------------------------------------------------
  // Phase 4: Post-Shell Clients & Controllers Setup
  // Corresponds to ChromeBrowserMainExtraPartsAsh::PreProfileInit()
  // initializing clients that connect to Ash Shell controllers.
  // --------------------------------------------------------------------------
  // Set up a test wallpaper controller client before signing in any users. At
  // the time a user logs in, Wallpaper controller relies on
  // WallpaperControllerClient to check if user data should be synced.
  wallpaper_controller_client_ =
      std::make_unique<TestWallpaperControllerClient>();
  shell->wallpaper_controller()->SetClient(wallpaper_controller_client_.get());

  // Disable the notification delay timer used to prevent non system
  // notifications from showing up right after login. This needs to be done
  // before any user sessions are added since the delay timer starts right
  // after that.
  SessionStateNotificationBlocker::SetUseLoginNotificationDelayForTest(false);

  // Cursor is visible by default in tests.
  shell->cursor_manager()->ShowCursor();

  system_tray_client_ = std::make_unique<TestSystemTrayClient>();
  shell->system_tray_model()->SetClient(system_tray_client_.get());
  prefs_provider_ = std::make_unique<TestPrefServiceProvider>();

  // Requires the AppListController the Shell creates.
  app_list_test_helper_ = std::make_unique<AppListTestHelper>();

  // SavedDeskTestHelper depends on account.
  saved_desk_test_helper_ = std::make_unique<SavedDeskTestHelper>();

  Shell::GetPrimaryRootWindow()->Show();
  Shell::GetPrimaryRootWindow()->GetHost()->Show();

  // Don't change the display size due to host size resize.
  display::test::DisplayManagerTestApi(shell->display_manager())
      .DisableChangeDisplayUponHostResize();

  // Create the test keyboard controller observer to respond to
  // OnLoadKeyboardContentsRequested().
  test_keyboard_controller_observer_ =
      std::make_unique<TestKeyboardControllerObserver>(
          shell->keyboard_controller());

  // Tests that change the display configuration generally don't care about the
  // notifications and the popup UI can interfere with things like cursors.
  shell->screen_layout_observer()->set_show_notifications_for_testing(false);

  // Disable display change animations in unit tests.
  DisplayConfigurationControllerTestApi(
      shell->display_configuration_controller())
      .SetDisplayAnimator(false);

  // Remove the app dragging animations delay for testing purposes.
  shell->overview_controller()->set_delayed_animation_task_delay_for_test(
      base::TimeDelta());

  // Tests expect empty wallpaper.
  shell->wallpaper_controller()->CreateEmptyWallpaperForTesting();

  // Native events and mouse movements are disabled by
  // `ui::DisableNativeUiEventDispatchDisabled()`. Just make sure that the the
  // mouse cursour is not on the screen by default.
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(-1000, -1000));
  shell->cursor_manager()->EnableMouseEvents();

  // Changing GestureConfiguration shouldn't make tests fail. These values
  // prevent unexpected events from being generated during tests. Such as
  // delayed events which create race conditions on slower tests.
  ui::GestureConfiguration* gesture_config =
      ui::GestureConfiguration::GetInstance();
  gesture_config->set_max_touch_down_duration_for_click_in_ms(800);
  gesture_config->set_long_press_time_in_ms(1000);
  gesture_config->set_max_touch_move_in_pixels_for_click(5);

  // Fake the |ec_lid_angle_driver_status_| in the unittests.
  AccelerometerReader::GetInstance()->SetECLidAngleDriverStatusForTesting(
      ECLidAngleDriverStatus::NOT_SUPPORTED);

  if (TabletMode::IsBoardTypeMarkedAsTabletCapable()) {
    shell->tablet_mode_controller()->OnDeviceListsComplete();
  }

  if (init_params.add_default_shelf_icon) {
    // Add a pinned app shortcut to Shelf, in order to reflect the unpinnable
    // Browser shortcut.
    ShelfTestUtil::AddAppShortcut("default_app", TYPE_BROWSER_SHORTCUT);
  }

  fwupd_download_client_ = std::make_unique<FakeFwupdDownloadClient>();

  session_controller_client_ = std::make_unique<TestSessionControllerClient>(
      shell->session_controller(), prefs_provider_.get(),
      init_params.create_signin_pref_service);
  session_controller_client_->set_pref_service_must_exist(
      !init_params.auto_create_prefs_services);
  session_controller_client_->InitializeAndSetClient();

  // Sign-in after UI is shown.
  if (!users_.empty()) {
    for (const auto& user : users_) {
      if (user.initial_login) {
        LogIn(*user.account_id);
      }
    }
  } else if (!init_params.users.empty()) {
    // Legacy login. See InitParams::use_legacy_login.
    // TODO(crbug.com/383441831): Remove Reset();
    session_controller_client_->Reset();

    const bool require_account_id = init_params.users.size() > 1;
    for (const auto& user : init_params.users) {
      CHECK(!require_account_id || user.account_id.has_value());
      if (user.initial_login) {
        SimulateUserLogin(user);
      }
    }
  }
}

input_method::MockInputMethodManagerImpl*
AshTestHelper::input_method_manager() {
  return scoped_input_method_manager_ ? scoped_input_method_manager_->get()
                                      : nullptr;
}

display::Display AshTestHelper::GetSecondaryDisplay() const {
  return display::test::DisplayManagerTestApi(Shell::Get()->display_manager())
      .GetSecondaryDisplay();
}

void AshTestHelper::LogIn(const AccountId& account_id) {
  CHECK(user_session_test_environment_)
      << "LogIn() requires UserSessionTestEnvironment created by "
         "AshTestHelper";
  auto* user_manager = user_manager::UserManager::Get();
  if (account_id == user_manager::GuestAccountId()) {
    // As in production, a guest user is created on login.
    CHECK(!user_manager->FindUser(account_id))
        << "Guest user must not be registered in advance";
    CHECK(user_session_test_environment_->AddGuestUser());
  }
  LogInInternal(account_id, /*new_user=*/false, FindLoginInfo(account_id));
}

void AshTestHelper::AddNewUserThenLogIn(const LoginInfo& login_info) {
  CHECK(user_session_test_environment_)
      << "AddNewUserThenLogIn() requires UserSessionTestEnvironment "
         "created by AshTestHelper";
  // As in production, a new user can be added only before the first login.
  CHECK(session_manager::SessionManager::Get()->sessions().empty())
      << "AddNewUserThenLogIn() must be called before any login";
  CHECK_EQ(Shell::Get()->session_controller()->NumberOfLoggedInUsers(), 0)
      << "AddNewUserThenLogIn() must be called before any login";
  CHECK(login_info.account_id) << "LoginInfo::account_id must be specified";
  const AccountId& account_id = *login_info.account_id;
  CHECK(!user_manager::UserManager::Get()->FindUser(account_id))
      << account_id << " is already registered";
  RegisterUser(login_info);
  LogInInternal(account_id, /*new_user=*/true, &login_info);
}

AccountId AshTestHelper::SimulateUserLogin(const LoginInfo& login_info,
                                           bool activate_session) {
  return LogInAsh(login_info, activate_session, /*is_new_profile=*/false);
}

AccountId AshTestHelper::SimulateNewUserFirstLogin(const LoginInfo& login_info,
                                                   bool activate_session) {
  return LogInAsh(login_info, activate_session, /*is_new_profile=*/true);
}

void AshTestHelper::RegisterUser(const LoginInfo& login_info) {
  test::UserSessionTestEnvironment& user_session_test_environment =
      CHECK_DEREF(user_session_test_environment_.get());
  const AccountId& account_id = login_info.account_id.value();
  user_manager::User* user = nullptr;
  switch (login_info.user_type) {
    case user_manager::UserType::kRegular:
    case user_manager::UserType::kChild:
      CHECK(!account_id.GetGaiaId().empty())
          << "AccountId with GaiaId is required for " << login_info.user_type
          << " user: " << account_id;
      user = login_info.user_type == user_manager::UserType::kRegular
                 ? user_session_test_environment.AddRegularUser(account_id)
                 : user_session_test_environment.AddChildUser(account_id);
      break;
    case user_manager::UserType::kGuest:
      CHECK_EQ(account_id, user_manager::GuestAccountId());
      user = user_session_test_environment.AddGuestUser();
      break;
    case user_manager::UserType::kPublicAccount:
      user = user_session_test_environment.AddPublicAccountUser(
          account_id.GetUserEmail());
      break;
    case user_manager::UserType::kKioskChromeApp:
      user = user_session_test_environment.AddKioskChromeAppUser(
          account_id.GetUserEmail());
      break;
    case user_manager::UserType::kKioskWebApp:
      user = user_session_test_environment.AddKioskWebAppUser(
          account_id.GetUserEmail());
      break;
    case user_manager::UserType::kKioskIWA:
      user = user_session_test_environment.AddKioskIwaUser(
          account_id.GetUserEmail());
      break;
    case user_manager::UserType::kKioskArcvmApp:
      NOTREACHED() << "Registering " << login_info.user_type
                   << " user is not supported";
  }
  CHECK(user) << "Failed to register " << login_info.user_type << " user "
              << account_id;
}

void AshTestHelper::LogInInternal(const AccountId& account_id,
                                  bool new_user,
                                  const LoginInfo* given_login_info) {
  const user_manager::User* user =
      user_manager::UserManager::Get()->FindUser(account_id);
  CHECK(user) << account_id << " is not registered";
  const AccountId registered_account_id = user->GetAccountId();

  // Build LoginInfo for ash's SessionController.
  // TODO(crbug.com/473653626): All the information should be taken from
  // UserManager etc. Currently, the information given via
  // InitParams::users or AddNewUserThenLogIn() is used if available, and
  // for users registered in other ways (e.g.
  // `user_session_test_environment().Add*User()`), only the user type is
  // taken from UserManager. Having multiple paths should be transitional.
  LoginInfo login_info;
  if (given_login_info) {
    login_info.display_email = given_login_info->display_email;
    if (given_login_info->init_pref_service_value) {
      login_info.init_pref_service_value =
          given_login_info->init_pref_service_value->Clone();
    }
    login_info.is_ephemeral = given_login_info->is_ephemeral;
    login_info.given_name = given_login_info->given_name;
    login_info.is_account_managed = given_login_info->is_account_managed;
  }
  login_info.account_id = registered_account_id;
  login_info.user_type = user->GetType();

  user_session_test_environment_->LogIn(registered_account_id, new_user);
  logged_in_via_log_in_ = true;

  // In production, whether the screen can be locked is given to ash's
  // SessionController based on the users (see User::CanLock()). Allow it
  // here on the first login, and LogInAsh() below disallows it for kiosk and
  // guest users.
  // TODO(crbug.com/473653626): Take it from UserManager.
  auto* session_manager = session_manager::SessionManager::Get();
  if (session_manager->sessions().size() == 1) {
    session_controller_client_->SetCanLockScreen(true);
  }
  LogInAsh(login_info, /*activate_session=*/true, /*is_new_profile=*/new_user);

  // For a secondary user, SessionManager switches the active session on the
  // Profile creation, which happens only if UserSessionTestEnvironment has
  // the Delegate. Switch here otherwise.
  if (CHECK_DEREF(session_manager->GetActiveSession()).account_id() !=
      registered_account_id) {
    session_manager->SwitchActiveSession(registered_account_id);
  }
}

AccountId AshTestHelper::LogInAsh(const LoginInfo& login_info,
                                  bool activate_session,
                                  bool is_new_profile) {
  AccountId account_id =
      session_controller_client_->AddUserSession(login_info, is_new_profile);

  // Taken some concept from User::CanLock(). Kiosk/Guest accounts are
  // disallowed to lock screen here. Other accounts are allowed by default.
  // We may need to consider the pref following the production behavior.
  switch (login_info.user_type) {
    case user_manager::UserType::kRegular:
    case user_manager::UserType::kChild:
    case user_manager::UserType::kPublicAccount:
      break;
    case user_manager::UserType::kKioskChromeApp:
    case user_manager::UserType::kKioskWebApp:
    case user_manager::UserType::kKioskIWA:
    case user_manager::UserType::kGuest:
    case user_manager::UserType::kKioskArcvmApp:
      session_controller_client_->SetCanLockScreen(false);
      break;
  }

  session_controller_client_->SwitchActiveUser(account_id);

  if (activate_session) {
    session_controller_client_->SetSessionState(
        session_manager::SessionState::ACTIVE);
  }

  return account_id;
}

const LoginInfo* AshTestHelper::FindLoginInfo(
    const AccountId& account_id) const {
  auto it = std::ranges::find(users_, account_id, [](const LoginInfo& info) {
    return *info.account_id;
  });
  return it != users_.end() ? &*it : nullptr;
}

}  // namespace ash
