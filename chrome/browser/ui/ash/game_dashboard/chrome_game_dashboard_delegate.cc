// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/game_dashboard/chrome_game_dashboard_delegate.h"

#include "ash/multi_user/multi_user_window_manager.h"
#include "ash/shell.h"
#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/apps/app_service/metrics/app_platform_metrics.h"
#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/growth/campaigns_constants.h"
#include "chromeos/ash/components/growth/campaigns_manager.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/arc/compat_mode/arc_resize_lock_manager.h"
#include "chromeos/ash/experiences/arc/compat_mode/compat_mode_button_controller.h"
#include "chromeos/ash/experiences/arc/session/connection_holder.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "content/public/browser/browser_context.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

ChromeGameDashboardDelegate::ChromeGameDashboardDelegate() = default;

ChromeGameDashboardDelegate::~ChromeGameDashboardDelegate() = default;

void ChromeGameDashboardDelegate::GetIsGame(const std::string& app_id,
                                            IsGameCallback callback) {
  // Get the app category from ArcAppListPrefs.
  const session_manager::Session* primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  CHECK(primary_session);
  content::BrowserContext* browser_context =
      ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          primary_session->account_id());
  CHECK(browser_context);
  auto* arc_app_list_prefs = ArcAppListPrefs::Get(browser_context);
  if (!arc_app_list_prefs) {
    // If there's no ArcAppListPrefs, assume the app is not a game.
    std::move(callback).Run(/*is_game=*/false);
    return;
  }
  const auto app_category = arc_app_list_prefs->GetAppCategory(app_id);
  // If the category is anything except `kUndefined`, fire the callback,
  // otherwise, retrieve the category from ARC.
  if (app_category != arc::mojom::AppCategory::kUndefined) {
    std::move(callback).Run(app_category == arc::mojom::AppCategory::kGame);
    return;
  }

  auto* app_instance = ARC_GET_INSTANCE_FOR_METHOD(
      arc_app_list_prefs->app_connection_holder(), GetAppCategory);
  if (!app_instance) {
    // If there's no app instance, assume the app is not a game.
    std::move(callback).Run(/*is_game=*/false);
    return;
  }

  app_instance->GetAppCategory(
      arc_app_list_prefs->GetAppPackageName(app_id),
      base::BindOnce(&ChromeGameDashboardDelegate::OnReceiveAppCategory,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

std::string ChromeGameDashboardDelegate::GetArcAppName(
    const std::string& app_id) const {
  // Get the app category from ArcAppListPrefs.
  const session_manager::Session* primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  CHECK(primary_session);
  content::BrowserContext* browser_context =
      ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          primary_session->account_id());
  CHECK(browser_context);

  auto app_info = ArcAppListPrefs::Get(browser_context)->GetApp(app_id);
  if (!app_info) {
    LOG(ERROR) << "Failed to get app info: " << app_id << ".";
    return std::string();
  }
  return app_info->name;
}

void ChromeGameDashboardDelegate::RecordGameWindowOpenedEvent(
    aura::Window* window) {
  auto* campaigns_manager = growth::CampaignsManager::Get();
  if (campaigns_manager) {
    campaigns_manager->RecordEvent(
        growth::kGrowthCampaignsEventGameWindowOpened);
  }

  auto* session_manager = session_manager::SessionManager::Get();
  CHECK(session_manager);
  const auto* primary_session = session_manager->GetPrimarySession();
  if (session_manager->GetActiveSession() != primary_session) {
    return;
  }

  ash::MultiUserWindowManager* multi_user_window_manager =
      ash::Shell::Get()->multi_user_window_manager();
  if (multi_user_window_manager) {
    // If multi user is not enabled, `MultiUserWindowManagerStub` is set. It
    // returns an invalid account id.
    const AccountId& account_id =
        multi_user_window_manager->GetWindowOwner(window);
    if (account_id.is_valid() && primary_session->account_id() != account_id) {
      return;
    }
  }
}

void ChromeGameDashboardDelegate::ShowResizeToggleMenu(aura::Window* window) {
  DCHECK(window) << "Window needed to show compat mode toggle menu.";
  GetCompatModeButtonController()->ShowResizeToggleMenu(
      window,
      /*callback=*/base::DoNothing());
}

ukm::SourceId ChromeGameDashboardDelegate::GetUkmSourceId(
    const std::string& app_id) {
  // Get the ukm source id from apps::AppPlatformMetrics.
  const session_manager::Session* primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  CHECK(primary_session);
  content::BrowserContext* browser_context =
      ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          primary_session->account_id());
  CHECK(browser_context);
  return apps::AppPlatformMetrics::GetSourceId(
      Profile::FromBrowserContext(browser_context), app_id);
}

void ChromeGameDashboardDelegate::RemoveUkmSourceId(ukm::SourceId source_id) {
  if (source_id == ukm::kInvalidSourceId) {
    return;
  }
  apps::AppPlatformMetrics::RemoveSourceId(source_id);
}

arc::CompatModeButtonController*
ChromeGameDashboardDelegate::GetCompatModeButtonController() {
  if (!compat_mode_button_controller_) {
    const session_manager::Session* primary_session =
        session_manager::SessionManager::Get()->GetPrimarySession();
    CHECK(primary_session);
    content::BrowserContext* browser_context =
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            primary_session->account_id());
    CHECK(browser_context)
        << "Cannot retrieve the CompatModeButtonController without "
           "a valid user profile.";
    auto* resize_lock_manager =
        arc::ArcResizeLockManager::GetForBrowserContext(browser_context);
    CHECK(resize_lock_manager) << "Received a null ArcResizeLockManager.";
    compat_mode_button_controller_ =
        resize_lock_manager->compat_mode_button_controller()->GetWeakPtr();
    CHECK(compat_mode_button_controller_)
        << "Received a null CompatModeButtonController from "
           "ArcResizeLockManager.";
  }
  return compat_mode_button_controller_.get();
}

void ChromeGameDashboardDelegate::OnReceiveAppCategory(
    IsGameCallback callback,
    arc::mojom::AppCategory category) {
  std::move(callback).Run(category == arc::mojom::AppCategory::kGame);
}
