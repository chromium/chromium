// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/wm/coral_delegate_impl.h"

#include "ash/constants/generative_ai_country_restrictions.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ref.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/ash/app_restore/full_restore_app_launch_handler.h"
#include "chrome/browser/ash/app_restore/full_restore_service.h"
#include "chrome/browser/ash/app_restore/full_restore_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/desks/desks_templates_app_launch_handler.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/initial_webui/window_creation.h"
#include "chrome/browser/ui/webui/ash/scanner_feedback_dialog/scanner_feedback_dialog.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/browser_delegate/browser_type.h"
#include "chromeos/ash/services/coral/public/mojom/coral_service.mojom.h"
#include "chromeos/ui/wm/desks/desks_helper.h"
#include "components/account_id/account_id.h"
#include "components/app_constants/constants.h"
#include "components/app_restore/restore_data.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"

namespace {

constexpr base::TimeDelta kClearLaunchDataDuration = base::Seconds(20);

// Returns the first `AppRestoreData` in `restore_data` associated with
// `app_id`. If one is found, the also `out_window_id` will have the window id
// of the first window associated with that app.
// TODO(http://crbug.com/365839465): The window id should also be passed
// through the pipeline.
app_restore::AppRestoreData* GetFirstAppRestoreData(
    app_restore::RestoreData* restore_data,
    const std::string& app_id,
    int32_t& out_window_id) {
  if (!restore_data) {
    return nullptr;
  }
  auto launch_list_it = restore_data->app_id_to_launch_list().find(app_id);
  if (launch_list_it == restore_data->app_id_to_launch_list().end()) {
    return nullptr;
  }
  const app_restore::RestoreData::LaunchList& launch_list =
      launch_list_it->second;
  if (launch_list.empty()) {
    return nullptr;
  }
  out_window_id = launch_list.begin()->first;
  return launch_list.begin()->second.get();
}

// Converts a coral `group` to a full restore struct that can be used by
// `DesksTemplatesAppLaunchHandler` to create a browser and launch apps.
std::unique_ptr<app_restore::RestoreData> CoralGroupToRestoreData(
    coral::mojom::GroupPtr group,
    Profile* profile) {
  auto restore_data = std::make_unique<app_restore::RestoreData>();
  std::vector<GURL> tab_urls;
  std::vector<std::string> app_ids;
  for (const coral::mojom::EntityPtr& entity : group->entities) {
    if (entity->is_tab()) {
      tab_urls.push_back(entity->get_tab()->url);
    } else if (entity->is_app()) {
      app_ids.push_back(entity->get_app()->id);
    }
  }

  if (!tab_urls.empty()) {
    auto& launch_list =
        restore_data
            ->mutable_app_id_to_launch_list()[app_constants::kChromeAppId];
    // All tabs go into the same window.
    auto& app_restore_data =
        launch_list[/*window_id=*/BrowserWindowCreateParams::kDefaultRestoreId];
    app_restore_data = std::make_unique<app_restore::AppRestoreData>();
    app_restore_data->browser_extra_info.urls = std::move(tab_urls);
  }

  app_restore::RestoreData* full_restore_restore_data =
      ash::full_restore::FullRestoreServiceFactory::GetForProfile(profile)
          ->app_launch_handler()
          ->restore_data();
  for (const std::string& app_id : app_ids) {
    // TODO(http://crbug.com/365839465): The window id should also be passed
    // through the pipeline. For now we just use the first window restore data
    // as multi window apps are rare.
    int32_t window_id;
    app_restore::AppRestoreData* full_restore_app_restore_data =
        GetFirstAppRestoreData(full_restore_restore_data, app_id, window_id);
    if (!full_restore_app_restore_data) {
      // TODO(zxdan): PWA's need a window id to be identified. For now we will
      // launch apps without full restore data at default positions.
      auto& new_launch_list =
          restore_data->mutable_app_id_to_launch_list()[app_id];
      auto& new_app_restore_data = new_launch_list[/*window_id=*/0];
      new_app_restore_data = std::make_unique<app_restore::AppRestoreData>();
      new_app_restore_data->container = 0;
      new_app_restore_data->display_id =
          display::Screen::Get()->GetPrimaryDisplay().id();
      new_app_restore_data->disposition = 3;
      continue;
    }
    auto& launch_list = restore_data->mutable_app_id_to_launch_list()[app_id];
    auto& app_restore_data = launch_list[window_id];
    app_restore_data = full_restore_app_restore_data->Clone();
  }

  return restore_data;
}

const AccountId* GetActiveAccountId() {
  // TODO(crbug.com/278643115): Take the `account_id` from the callers.
  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  return active_session ? &active_session->account_id() : nullptr;
}

content::BrowserContext* GetActiveUserBrowserContext() {
  const AccountId* active_account_id = GetActiveAccountId();
  if (!active_account_id) {
    return nullptr;
  }

  return ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
      *active_account_id);
}

// Gets profile from the active user.
Profile* GetActiveUserProfile() {
  if (auto* browser_context = GetActiveUserBrowserContext()) {
    return Profile::FromBrowserContext(browser_context);
  }
  return nullptr;
}

// Creates an empty browser window (with no initial tabs) on the active desk
// for `CoralDelegateImpl::MoveTabsInGroupToNewDesk()` to move existing tabs
// into, matching `chrome::MoveTabsToNewWindow()`.
ash::BrowserDelegate* CreateBrowser(const AccountId& account_id) {
  content::BrowserContext* browser_context =
      ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          account_id);
  CHECK(browser_context);

  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_NORMAL,
                                   Profile::FromBrowserContext(browser_context),
                                   /*user_gesture=*/false);
  params.should_trigger_session_restore = false;
  return ash::BrowserController::GetInstance()->GetDelegate(
      initial_webui::CreateBrowserWindowAndRecordCreationSource(
          std::move(params),
          initial_webui::NewWindowCreationSource::kMoveTabsToNewWindow));
}

// Finds the first tab with `url` in a normal browser for `account_id` on the
// desk at `src_desk_index`, and returns the source browser and tab index.
ash::BrowserDelegate* FindTabOnDeskAtIndex(const GURL& url,
                                           int& out_tab_index,
                                           size_t src_desk_index,
                                           const AccountId& account_id) {
  out_tab_index = -1;
  auto* desks_helper = chromeos::DesksHelper::Get();
  ash::BrowserDelegate* found_browser = nullptr;
  ash::BrowserController::GetInstance()->ForEachBrowser(
      ash::BrowserController::kAscendingActivationTime,
      [&](ash::BrowserDelegate& browser) {
        // Guarantee the window belongs to the desk with the given `index`.
        if (!desks_helper->BelongsToDesk(browser.GetNativeWindow(),
                                         src_desk_index)) {
          return ash::BrowserController::kContinueIteration;
        }

        if (browser.GetType() != ash::BrowserType::kNormal ||
            browser.IsOffTheRecord() || browser.GetAccountId() != account_id) {
          return ash::BrowserController::kContinueIteration;
        }

        int idx = 0;
        for (tabs::TabInterface* tab : browser.GetTabIterator()) {
          // Must be consistent with the URL reported by TabClusterUIClient.
          if (tab->GetContents()->GetLastCommittedURL() == url) {
            out_tab_index = idx;
            found_browser = &browser;
            break;
          }
          idx++;
        }
        return found_browser ? ash::BrowserController::kBreakIteration
                             : ash::BrowserController::kContinueIteration;
      });
  return found_browser;
}

}  // namespace

CoralDelegateImpl::CoralDelegateImpl(
    const ApplicationLocaleStorage* application_locale_storage,
    const variations::VariationsService* variations_service)
    : application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      variations_service_(CHECK_DEREF(variations_service)) {}

CoralDelegateImpl::~CoralDelegateImpl() = default;

void CoralDelegateImpl::OnPostLoginLaunchComplete(const base::Token& group_id) {
  app_launch_handlers_.erase(group_id);
}

void CoralDelegateImpl::LaunchPostLoginGroup(coral::mojom::GroupPtr group) {
  // There is an ongoing restore if the app launch handler with given group id
  // exists.
  const base::Token group_id = group->id;
  if (app_launch_handlers_.contains(group_id)) {
    return;
  }

  Profile* active_profile = GetActiveUserProfile();
  if (!active_profile) {
    return;
  }

  // `active_profile` is the Profile of the active user, so the AppService for
  // the user must be available.
  app_launch_handlers_[group_id] =
      std::make_unique<DesksTemplatesAppLaunchHandler>(
          active_profile,
          apps::AppServiceRegistry::Get()->Find(
              CHECK_DEREF(GetActiveAccountId())),
          DesksTemplatesAppLaunchHandler::Type::kCoral);
  app_launch_handlers_[group_id]->LaunchCoralGroup(
      CoralGroupToRestoreData(std::move(group), active_profile),
      DesksTemplatesAppLaunchHandler::GetNextLaunchId());

  // Clears the launch handler after a given duration.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&CoralDelegateImpl::OnPostLoginLaunchComplete,
                     weak_ptr_factory_.GetWeakPtr(), group_id),
      kClearLaunchDataDuration);
}

void CoralDelegateImpl::MoveTabsInGroupToNewDesk(
    const std::vector<coral::mojom::Tab>& tabs,
    size_t src_desk_index) {
  const AccountId& active_account_id = CHECK_DEREF(GetActiveAccountId());

  ash::BrowserDelegate* target_browser = nullptr;
  for (const auto& tab : tabs) {
    // Find the index of the tab item on its browser window.
    const auto& tab_url = tab.url;
    int tab_index = -1;
    ash::BrowserDelegate* source_browser = FindTabOnDeskAtIndex(
        tab_url, tab_index, src_desk_index, active_account_id);
    if (source_browser) {
      // Create a browser on the new desk if there is none.
      if (!target_browser) {
        target_browser = CreateBrowser(active_account_id);
        if (!target_browser) {
          break;
        }
      }
      source_browser->MoveTab(tab_index, *target_browser);
    }
  }

  if (target_browser) {
    target_browser->ShowInactive();
  }
}

int CoralDelegateImpl::GetChromeDefaultRestoreId() {
  return BrowserWindowCreateParams::kDefaultRestoreId;
}

void CoralDelegateImpl::OpenFeedbackDialog(
    const std::string& group_description,
    ash::ScannerDelegate::SendFeedbackCallback send_feedback_callback) {
  auto* dialog = new ash::ScannerFeedbackDialog(
      ash::ScannerFeedbackInfo(group_description, nullptr),
      std::move(send_feedback_callback));
  dialog->ShowSystemDialogForBrowserContext(GetActiveUserBrowserContext());
}

bool CoralDelegateImpl::GetGenAILocationAvailability() {
  return ash::IsGenerativeAiAllowedForCountry(
      variations_service_->GetLatestCountry());
}

base::i18n::LanguageTag CoralDelegateImpl::GetSystemLanguage() {
  return application_locale_storage_->GetTag().WithLanguageSubtagOnly();
}
