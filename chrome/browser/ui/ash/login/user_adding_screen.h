// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ASH_LOGIN_USER_ADDING_SCREEN_H_
#define CHROME_BROWSER_UI_ASH_LOGIN_USER_ADDING_SCREEN_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/observer_list.h"
#include "chrome/browser/ui/ash/login/user_adding_screen_input_methods_controller.h"
#include "components/account_id/account_id.h"

class ApplicationLocaleStorage;
class PrefService;

namespace component_updater {
class ComponentManagerAsh;
}  // namespace component_updater

namespace metrics {
class MetricsService;
}  // namespace metrics

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace policy {
class BrowserPolicyConnectorAsh;
class DeviceRestrictionScheduleController;
}  // namespace policy

namespace user_manager {
class MultiUserSignInPolicyController;
}  // namespace user_manager

namespace ash {

namespace system {
class SystemClock;
}  // namespace system

class LoginDisplayHost;

// Screen for adding users into a multi-profile session.
class UserAddingScreen {
 public:
  struct Observer {
    virtual void OnBeforeUserAddingScreenStarted() {}
    virtual void OnUserAddingFinished() {}
    virtual ~Observer() = default;
  };

  // Only one instance may exist at a time.
  // `local_state`, `metrics_service`, `application_locale_storage`,
  // `browser_policy_connector_ash`, `device_restriction_schedule_controller`,
  // `multi_user_sign_in_policy_controller`, and `system_clock` must not be null
  // and must outlive `this`.
  // `shared_url_loader_factory` and `component_manager_ash` must not be null.
  UserAddingScreen(
      PrefService* local_state,
      ::metrics::MetricsService* metrics_service,
      ApplicationLocaleStorage* application_locale_storage,
      scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
      policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
      scoped_refptr<component_updater::ComponentManagerAsh>
          component_manager_ash,
      policy::DeviceRestrictionScheduleController*
          device_restriction_schedule_controller,
      const user_manager::MultiUserSignInPolicyController*
          multi_user_sign_in_policy_controller,
      system::SystemClock* system_clock);
  UserAddingScreen(const UserAddingScreen&) = delete;
  UserAddingScreen& operator=(const UserAddingScreen&) = delete;
  ~UserAddingScreen();

  // Returns the global instance.
  static UserAddingScreen* Get();

  void Start();
  void Cancel();
  bool IsRunning() const;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  void OnDisplayHostCompletion();

  const raw_ref<PrefService> local_state_;
  const raw_ref<::metrics::MetricsService> metrics_service_;
  const raw_ref<ApplicationLocaleStorage> application_locale_storage_;
  const scoped_refptr<network::SharedURLLoaderFactory>
      shared_url_loader_factory_;
  const raw_ref<policy::BrowserPolicyConnectorAsh>
      browser_policy_connector_ash_;
  const scoped_refptr<component_updater::ComponentManagerAsh>
      component_manager_ash_;
  const raw_ref<policy::DeviceRestrictionScheduleController>
      device_restriction_schedule_controller_;
  const raw_ref<const user_manager::MultiUserSignInPolicyController>
      multi_user_sign_in_policy_controller_;
  const raw_ref<system::SystemClock> system_clock_;

  base::ObserverList<Observer>::UncheckedAndDanglingUntriaged observers_;
  raw_ptr<LoginDisplayHost, DanglingUntriaged> display_host_ = nullptr;

  UserAddingScreenInputMethodsController im_controller_;

  // The user whose session the screen was opened on top of, so that Cancel()
  // can put their wallpaper back and the input methods controller can tell
  // whether a different user is active once the screen is gone. Empty when
  // the screen was opened from the login screen, where no session exists.
  std::optional<AccountId> interrupted_user_;
};

}  // namespace ash

#endif  // CHROME_BROWSER_UI_ASH_LOGIN_USER_ADDING_SCREEN_H_
