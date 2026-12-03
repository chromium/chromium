// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/login/user_adding_screen.h"

#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "chrome/browser/ash/login/screens/user_selection_screen.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/ui/ash/login/login_display_host.h"
#include "chrome/browser/ui/ash/login/login_display_host_mojo.h"
#include "chrome/browser/ui/ash/wallpaper/wallpaper_controller_client_impl.h"
#include "components/component_updater/ash/component_manager_ash.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace ash {
namespace {

UserAddingScreen* g_instance = nullptr;

}  // namespace

UserAddingScreen::UserAddingScreen(
    PrefService* local_state,
    ::metrics::MetricsService* metrics_service,
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    policy::BrowserPolicyConnectorAsh* browser_policy_connector_ash,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    const user_manager::MultiUserSignInPolicyController*
        multi_user_sign_in_policy_controller,
    system::SystemClock* system_clock)
    : local_state_(CHECK_DEREF(local_state)),
      metrics_service_(CHECK_DEREF(metrics_service)),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      shared_url_loader_factory_(std::move(shared_url_loader_factory)),
      browser_policy_connector_ash_(CHECK_DEREF(browser_policy_connector_ash)),
      component_manager_ash_(std::move(component_manager_ash)),
      device_restriction_schedule_controller_(
          CHECK_DEREF(device_restriction_schedule_controller)),
      multi_user_sign_in_policy_controller_(
          CHECK_DEREF(multi_user_sign_in_policy_controller)),
      system_clock_(CHECK_DEREF(system_clock)) {
  CHECK(shared_url_loader_factory_);
  CHECK(component_manager_ash_);
  CHECK(!g_instance);
  g_instance = this;
}

UserAddingScreen::~UserAddingScreen() {
  CHECK_EQ(g_instance, this);
  g_instance = nullptr;
}

// static
UserAddingScreen* UserAddingScreen::Get() {
  CHECK(g_instance);
  return g_instance;
}

void UserAddingScreen::Start() {
  // TODO(crbug.com/403154552): Avoid g_browser_process.
  system::TimeZoneResolverManager* timezone_resolver_manager =
      g_browser_process->platform_part()->GetTimezoneResolverManager();

  CHECK(!IsRunning());
  display_host_ = new LoginDisplayHostMojo(
      &local_state_.get(), &metrics_service_.get(),
      &application_locale_storage_.get(), shared_url_loader_factory_,
      &browser_policy_connector_ash_.get(), component_manager_ash_,
      &device_restriction_schedule_controller_.get(),
      &multi_user_sign_in_policy_controller_.get(), &system_clock_.get(),
      timezone_resolver_manager, DisplayedScreen::USER_ADDING_SCREEN,
      /*update_geolocation_usage_allowed=*/false);

  // The screen adds a user to an existing session, but it is also reachable
  // from the login screen, where there is none yet.
  const session_manager::Session* const session =
      session_manager::SessionManager::Get()->GetActiveSession();
  interrupted_user_ =
      session ? std::make_optional(session->account_id()) : std::nullopt;

  // This triggers input method manager to filter login screen methods. This
  // should happen before setting user input method, which happens when focusing
  // user pod (triggered by SetSessionState)"
  im_controller_.OnScreenShown(interrupted_user_.has_value());

  for (auto& observer : observers_) {
    observer.OnBeforeUserAddingScreenStarted();
  }

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOGIN_SECONDARY);
  display_host_->StartUserAdding(base::BindOnce(
      &UserAddingScreen::OnDisplayHostCompletion, base::Unretained(this)));
}

void UserAddingScreen::Cancel() {
  CHECK(IsRunning());

  display_host_->CancelUserAdding();

  // Reset wallpaper if cancel adding user from multiple user sign in page.
  // Nothing was added, so the user to put back is the one the screen
  // interrupted.
  if (interrupted_user_.has_value()) {
    WallpaperControllerClientImpl::Get()->ShowUserWallpaper(
        interrupted_user_.value());
  }
}

bool UserAddingScreen::IsRunning() const {
  return display_host_ != nullptr;
}

void UserAddingScreen::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void UserAddingScreen::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void UserAddingScreen::OnDisplayHostCompletion() {
  CHECK(IsRunning());
  display_host_ = nullptr;

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::ACTIVE);

  // The user just added, or the one the screen interrupted if the adding was
  // cancelled.
  const session_manager::Session* const session =
      session_manager::SessionManager::Get()->GetActiveSession();
  const std::optional<AccountId> active_user =
      session ? std::make_optional(session->account_id()) : std::nullopt;
  im_controller_.OnScreenHidden(active_user != interrupted_user_);

  for (auto& observer : observers_) {
    observer.OnUserAddingFinished();
  }
}

}  // namespace ash
