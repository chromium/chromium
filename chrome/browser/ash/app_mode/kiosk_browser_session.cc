// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/app_mode/kiosk_browser_session.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/constants/ash_pref_names.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ash/app_mode/kiosk_browser_window_handler.h"
#include "chrome/browser/ash/app_mode/kiosk_metrics_service.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"

using extensions::AppWindow;
using extensions::AppWindowRegistry;

namespace chromeos {

class KioskBrowserSession::AppWindowHandler
    : public AppWindowRegistry::Observer {
 public:
  explicit AppWindowHandler(KioskBrowserSession* session)
      : kiosk_browser_session_(session) {}
  AppWindowHandler(const AppWindowHandler&) = delete;
  AppWindowHandler& operator=(const AppWindowHandler&) = delete;
  ~AppWindowHandler() override = default;

  void Init(Profile* profile, const std::string& app_id) {
    CHECK(!window_registry_, base::NotFatalUntil::M161);
    window_registry_ = AppWindowRegistry::Get(profile);
    if (window_registry_) {
      window_registry_->AddObserver(this);
    }
    app_id_ = app_id;
  }

 private:
  // extensions::AppWindowRegistry::Observer overrides:
  void OnAppWindowAdded(AppWindow* app_window) override {
    if (app_window->extension_id() != app_id_) {
      return;
    }

    app_window_created_ = true;
  }

  void OnAppWindowRemoved(AppWindow* app_window) override {
    if (!app_window_created_ ||
        !window_registry_->GetAppWindowsForApp(app_id_).empty()) {
      return;
    }

    LOG(WARNING) << "Last app window removed, ending kiosk session.";
    kiosk_browser_session_->Shutdown();
    window_registry_->RemoveObserver(this);
  }

  const raw_ptr<KioskBrowserSession> kiosk_browser_session_;
  raw_ptr<AppWindowRegistry> window_registry_ = nullptr;
  std::string app_id_;
  bool app_window_created_ = false;
};

KioskBrowserSession::KioskBrowserSession(PrefService* local_state,
                                         Profile* profile)
    : KioskBrowserSession(local_state,
                          profile,
                          base::BindOnce(chrome::AttemptUserExit)) {}

KioskBrowserSession::KioskBrowserSession(PrefService* local_state,
                                         Profile* profile,
                                         base::OnceClosure attempt_user_exit)
    : KioskBrowserSession(profile,
                          std::move(attempt_user_exit),
                          std::make_unique<KioskMetricsService>(local_state)) {}

KioskBrowserSession::~KioskBrowserSession() {
  if (!is_shutting_down()) {
    metrics_service_->RecordKioskSessionStopped();
  }
}

// static
std::unique_ptr<KioskBrowserSession> KioskBrowserSession::CreateForTesting(
    PrefService* local_state,
    Profile* profile,
    base::OnceClosure attempt_user_exit,
    const std::vector<std::string>& crash_dirs) {
  return base::WrapUnique(new KioskBrowserSession(
      profile, std::move(attempt_user_exit),
      KioskMetricsService::CreateForTesting(local_state, crash_dirs)));
}

void KioskBrowserSession::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(ash::prefs::kKioskMetrics);
}

void KioskBrowserSession::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(ash::prefs::kNewWindowsInKioskAllowed, false);
  registry->RegisterBooleanPref(ash::prefs::kKioskTroubleshootingToolsEnabled,
                                false);
  registry->RegisterListPref(
      ash::prefs::kKioskBrowserPermissionsAllowedForOrigins,
      PrefRegistrySimple::NO_REGISTRATION_FLAGS);
  registry->RegisterBooleanPref(ash::prefs::kKioskWebAppOfflineEnabled, true);
  registry->RegisterBooleanPref(ash::prefs::kKioskPinchToZoomAllowed, true);
  registry->RegisterBooleanPref(ash::prefs::kKioskChromeAppsForceAllowed,
                                false);
  registry->RegisterBooleanPref(
      ash::prefs::kKioskApplicationLogCollectionEnabled, false);
}

void KioskBrowserSession::InitForChromeAppKiosk(const std::string& app_id) {
  app_window_handler_ = std::make_unique<AppWindowHandler>(this);
  app_window_handler_->Init(profile(), app_id);
  CreateBrowserWindowHandler(std::nullopt);
  metrics_service_->RecordKioskSessionStarted();
}

void KioskBrowserSession::InitForWebKiosk(const webapps::AppId& web_app_id) {
  CreateBrowserWindowHandler(web_app_id);
  metrics_service_->RecordKioskSessionWebStarted();
}

void KioskBrowserSession::InitForIwaKiosk(const webapps::AppId& app_id) {
  CreateBrowserWindowHandler(app_id);
  metrics_service_->RecordKioskSessionIwaStarted();
}

void KioskBrowserSession::SetOnHandleBrowserCallbackForTesting(
    base::RepeatingCallback<void(bool is_closing)> callback) {
  on_handle_browser_callback_ = std::move(callback);
}

KioskBrowserSession::KioskBrowserSession(
    Profile* profile,
    base::OnceClosure attempt_user_exit,
    std::unique_ptr<KioskMetricsService> metrics_service)
    : profile_(profile),
      attempt_user_exit_(std::move(attempt_user_exit)),
      metrics_service_(std::move(metrics_service)) {}

void KioskBrowserSession::CreateBrowserWindowHandler(
    const std::optional<webapps::AppId>& web_app_id) {
  browser_window_handler_ = std::make_unique<KioskBrowserWindowHandler>(
      profile(), web_app_id,
      base::BindRepeating(&KioskBrowserSession::OnHandledNewBrowserWindow,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&KioskBrowserSession::Shutdown,
                     weak_ptr_factory_.GetWeakPtr()));
}

void KioskBrowserSession::OnHandledNewBrowserWindow(bool is_closing) {
  if (on_handle_browser_callback_) {
    on_handle_browser_callback_.Run(is_closing);
  }
}

void KioskBrowserSession::Shutdown() {
  if (is_shutting_down()) {
    return;
  }
  is_shutting_down_ = true;
  metrics_service_->RecordKioskSessionStopped();

  std::move(attempt_user_exit_).Run();
}

ash::BrowserDelegate* KioskBrowserSession::GetSettingsBrowserForTesting() {
  return browser_window_handler_
             ? browser_window_handler_
                   ->GetSettingsBrowserForTesting()  // IN-TEST
             : nullptr;
}

}  // namespace chromeos
