// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_DEMO_MODE_DEMO_SESSION_H_
#define CHROME_BROWSER_ASH_LOGIN_DEMO_MODE_DEMO_SESSION_H_

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/values.h"
#include "chrome/browser/ash/login/demo_mode/demo_mode_idle_handler.h"
#include "chrome/browser/ash/login/demo_mode/demo_mode_window_closer.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "components/account_id/account_id.h"
#include "components/component_updater/ash/component_manager_ash.h"
#include "components/services/app_service/public/cpp/app_registry_cache.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/core/session_manager_observer.h"
#include "components/user_manager/user_manager.h"
#include "extensions/browser/app_window/app_window_registry.h"

class ApplicationLocaleStorage;
class PrefService;

namespace base {
class OneShotTimer;
}  // namespace base

namespace component_updater {
class ComponentManagerAsh;
}  // namespace component_updater

namespace ash {

struct CountryCodeAndFullNamePair {
  std::string country_id;
  std::u16string country_name;
};

class DemoComponents;

// Type of demo mode configuration.
// Warning: DemoModeConfig is stored in local state. Existing entries should
// not be reordered and new values should be added at the end.
enum class DemoModeConfig : int {
  // No demo mode configuration or configuration unknown.
  kNone = 0,
  // Online enrollment into demo mode was established with DMServer.
  // Policies are applied from the cloud.
  kOnline = 1,
  // Deprecated: demo mode offline enrollment is not supported.
  // Offline enrollment into demo mode was established locally.
  // Offline policy set is applied to the device.
  kOfflineDeprecated = 2,
  // Add new entries above this line and make sure to update kLast value.
  kLast = kOfflineDeprecated,
};

// Tracks global demo session state, such as whether the demo session has
// started and the state of demo mode resources.
class DemoSession : public session_manager::SessionManagerObserver,
                    public user_manager::UserManager::UserSessionStateObserver,
                    public chromeos::PowerManagerClient::Observer,
                    public DemoModeIdleHandler::Observer {
 public:
  using DemoModeConfig = ash::DemoModeConfig;

  // Indicates the source of an app launch when in Demo mode for UMA
  // stat reporting purposes.  Because they are used for a UMA stat,
  // these values should not be changed or moved.
  enum class AppLaunchSource {
    // Logged when apps are launched from the Shelf in Demo Mode.
    kShelf = 0,

    // Logged when apps are launched from the App List in Demo Mode.
    kAppList = 1,

    // Obsolete. Logged by any Extension APIs used by the Highlights App to
    // launch apps in Demo Mode.
    // kExtensionApi = 2, OBSOLETE

    // Logged when apps are launched from the demo mode app.
    kDemoModeApp = 3,

    // Logged when apps are launched from the search result in the App List in
    // Demo Mode.
    kAppListQuery = 4,

    // Add future entries above this comment, in sync with enums.xml.
    // Update kMaxValue to the last value.
    kMaxValue = kAppListQuery
  };

  static constexpr char kCountryNotSelectedId[] = "N/A";

  DemoSession(const DemoSession&) = delete;
  DemoSession& operator=(const DemoSession&) = delete;

  static std::string DemoConfigToString(DemoModeConfig config);

  // TODO(b/366092466): Refactor demo code that not related to ChromeOS UI to
  // //chromeos/ash/components/demo_mode.

  // Returns current demo mode configuration.
  static DemoModeConfig GetDemoConfig(const PrefService& local_state);

  // Sets demo mode configuration for tests. Should be cleared by calling
  // ResetDemoConfigForTesting().
  static void SetDemoConfigForTesting(DemoModeConfig demo_config);

  // Resets demo mode configuration that was used for tests.
  static void ResetDemoConfigForTesting();

  // If the device is set up to run in demo mode, marks demo session as started,
  // and requests load of demo session resources.
  // Creates global DemoSession instance if required.
  //
  // `local_state` and `application_locale_storage` must be non-null and must
  // outlive the created DemoSession. (I.e., they must be valid until
  // `ShutDownIfInitialized` is called.)
  // `component_manager_ash` must be non-null.
  static DemoSession* StartIfInDemoMode(
      PrefService* local_state,
      const ApplicationLocaleStorage* application_locale_storage,
      scoped_refptr<component_updater::ComponentManagerAsh>
          component_manager_ash);

  // Deletes the global DemoSession instance if it was previously created.
  static void ShutDownIfInitialized();

  // Gets the global demo session instance. Returns nullptr if the DemoSession
  // instance has not yet been initialized (either by calling
  // StartIfInDemoMode() or PreloadOfflineResourcesIfInDemoMode()).
  static DemoSession* Get();

  // Returns the id of the screensaver app based on the board name.
  static std::string GetScreensaverAppId();

  // Returns whether the chrome extension app with `app_id` should be displayed
  // in app launcher in demo mode. Returns true for all apps in non-demo mode.
  static bool ShouldShowExtensionInAppLauncher(const std::string& app_id);

  // Returns whether the Web app with `app_id` should be shown in demo mode,
  // in any of launcher, search and shelf.
  // Returns true for the app in non-demo mode.
  static bool ShouldShowWebApp(const std::string& app_id);

  // Returns the list of countries that Demo Mode supports. Each country is
  // denoted by:
  // `value`: The ISO country code.
  // `title`: The display name of the country in the current locale.
  // `selected`: Whether the country is currently selected.
  static base::ListValue GetCountryList(
      PrefService& local_state,
      const base::i18n::LanguageTag& application_locale);

  // Records the launch of an app in Demo mode from the specified source.
  static void RecordAppLaunchSource(AppLaunchSource source);

  // Ensures that the load of demo session resources is requested.
  // `load_callback` will be run once the resource load finishes.
  void EnsureResourcesLoaded(base::OnceClosure load_callback);

  // Returns false if the app, which is normally pinned by policy, should
  // actually not be force-pinned because the device is in Demo Mode and
  // offline.
  bool ShouldShowAppInShelf(const std::string& app_id_or_package);

  // Sets app IDs and package names that shouldn't be pinned by policy when the
  // device is offline in Demo Mode.
  void OverrideIgnorePinPolicyAppsForTesting(std::vector<std::string> apps);

  void SetTimerForTesting(std::unique_ptr<base::OneShotTimer> timer);
  base::OneShotTimer* GetTimerForTesting();

  // user_manager::UserManager::UserSessionStateObserver:
  void ActiveUserChanged(user_manager::User* active_user) override;

  bool started() const { return started_; }

  // Returns the Demo App component path, which defines the directory that the
  // Demo Mode SWA should source its content from.
  // If the demo-mode-swa-content-directory switch is set, we retrieve the
  // content from there. Otherwise, the default location at
  // /run/imageloader/demo-mode-app is used. When copying the directory to a
  // custom location, make sure the permissions are set to 555.
  base::FilePath GetDemoAppComponentPath();

  const DemoComponents* components() const { return components_.get(); }

  // Removes the splash screen and stops the fallback timeout. It has no effect
  // if the splash screen is already removed or never shown.
  void RemoveSplashScreen();

  DemoModeIdleHandler* GetIdleHandlerForTest() const;

  // Gets blocking task runner for test to ensure blocking tasks get flushed.
  scoped_refptr<base::SequencedTaskRunner> GetBlockingTaskRunnerForTest();

 private:
  // `local_state` and `application_locale_storage` must be non-null and must
  // outlive `this`.
  // `component_manager_ash` must be non-null.
  DemoSession(PrefService* local_state,
              const ApplicationLocaleStorage* application_locale_storage,
              scoped_refptr<component_updater::ComponentManagerAsh>
                  component_manager_ash);
  ~DemoSession() override;

  // DemoModeIdleHandler::Observer:
  void OnLocalFilesCleanupCompleted() override;

  void OnDemoAppComponentLoaded(const AccountId& account_id);

  // Installs resources for Demo Mode from the offline demo mode resources, such
  // as photos and other media, into `account_id`'s Downloads folder.
  void InstallDemoResources(const AccountId& account_id);

  // Find image path then show the splash screen.
  void ConfigureAndStartSplashScreen();

  // Show, and set the fallback timeout to remove, the splash screen.
  void ShowSplashScreen(base::FilePath image_path);

  // session_manager::SessionManagerObserver:
  void OnSessionStateChanged() override;

  // Once received the keyboard brightness percentage, increase the keyboard
  // brightness to the max level.
  void SetKeyboardBrightnessToOneHundredPercentFromCurrentLevel(
      std::optional<double> keyboard_brightness_percentage);

  void RestoreDefaultLocaleForNextSession(const AccountId& account_id);

  const raw_ref<PrefService> local_state_;
  const raw_ref<const ApplicationLocaleStorage> application_locale_storage_;
  const scoped_refptr<component_updater::ComponentManagerAsh>
      component_manager_ash_;

  // Whether demo session has been started.
  bool started_ = false;

  // Apps that ShouldShowAndroidOrChromeAppInShelf() will check for if the
  // device is offline.
  std::vector<std::string> ignore_pin_policy_offline_apps_;

  std::unique_ptr<DemoComponents> components_;

  base::ScopedObservation<session_manager::SessionManager,
                          session_manager::SessionManagerObserver>
      session_manager_observation_{this};

  base::ScopedObservation<DemoModeIdleHandler, DemoModeIdleHandler::Observer>
      idle_handler_observation_{this};

  // The fallback timer that ensures the splash screen is removed in case the
  // screensaver app takes an extra long time to be shown.
  std::unique_ptr<base::OneShotTimer> remove_splash_screen_fallback_timer_;

  // Constructed when the demo mode user session starts.
  std::unique_ptr<DemoModeWindowCloser> window_closer_;

  bool splash_screen_activated_ = false;

  // Keep track of which app has been installed in demo mode.
  std::set<std::string> installed_app_;

  // Handle device idle action for demo mode. Affect both MGS and demo account
  // sessions. Constructed while demo app is available.
  std::unique_ptr<DemoModeIdleHandler> idle_handler_;

  // Task runner for file cleanup and re-install demo mode resource at the end
  // of shopper sessions.
  scoped_refptr<base::SequencedTaskRunner> blocking_task_runner_;

  base::WeakPtrFactory<DemoSession> weak_ptr_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_DEMO_MODE_DEMO_SESSION_H_
