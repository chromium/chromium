// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/organizer_panel/foreign_tabs_page_handler.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/webui/organizer_panel/organizer_panel_handler_utils.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "components/signin/public/base/signin_switches.h"
#endif

namespace {

base::Time GetTabTimestamp(const sessions::SessionTab& tab) {
  if (!tab.timestamp.is_null()) {
    return tab.timestamp;
  }
  if (!tab.navigations.empty()) {
    return tab.navigations.at(tab.normalized_navigation_index()).timestamp();
  }
  return base::Time();
}

}  // namespace

ForeignTabsPageHandler::ForeignTabsPageHandler(
    mojo::PendingReceiver<organizer_panel::mojom::ForeignTabsPageHandler>
        receiver,
    content::WebContents* web_contents)
    : receiver_(this, std::move(receiver)),
      web_contents_(web_contents),
      profile_(Profile::FromBrowserContext(web_contents->GetBrowserContext())) {
  CHECK(profile_);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  browser_window_changed_subscription_ =
      webui::RegisterBrowserWindowInterfaceChanged(
          web_contents_,
          base::BindRepeating(
              &ForeignTabsPageHandler::OnBrowserWindowInterfaceChanged,
              base::Unretained(this)));
  OnBrowserWindowInterfaceChanged();
#endif
}

ForeignTabsPageHandler::~ForeignTabsPageHandler() = default;

void ForeignTabsPageHandler::OpenTab(const std::string& session_tag,
                                     int32_t session_tab_id,
                                     OpenTabCallback callback) {
  base::ScopedClosureRunner callback_runner(std::move(callback));
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  content::WebContents* source_web_contents =
      browser->GetActiveTabInterface()
          ? browser->GetActiveTabInterface()->GetContents()
          : nullptr;
  if (!source_web_contents) {
    return;
  }
  SessionID tab_id = SessionID::FromSerializedValue(session_tab_id);
  if (!tab_id.is_valid()) {
    return;
  }
  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile_);
  if (!session_sync_service) {
    return;
  }
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service->GetOpenTabsUIDelegate();
  if (!open_tabs) {
    return;
  }
  const sessions::SessionTab* session_tab =
      open_tabs->GetForeignTab(session_tag, tab_id);
  if (!session_tab || session_tab->navigations.empty()) {
    return;
  }
  if (auto* controller = OrganizerPanelController::From(browser)) {
    controller->SetCloseAction(OrganizerPanelCloseAction::kOpenCrossDeviceTab);
  }
  SessionRestore::RestoreForeignSessionTab(
      source_web_contents, *session_tab,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

void ForeignTabsPageHandler::GetForeignTabs(GetForeignTabsCallback callback) {
  std::vector<organizer_panel::mojom::ForeignTabPtr> result;

  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile_);
  // This will be null if sync of the tab sync datatype are disabled.
  if (!session_sync_service) {
    std::move(callback).Run(std::move(result),
                            CanShowCrossDeviceSignInPromo(/*has_tabs=*/false));
    return;
  }

  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service->GetOpenTabsUIDelegate();
  std::vector<const sync_sessions::SyncedSession*> sessions =
      open_tabs ? open_tabs->GetAllForeignSessions(
                      sync_sessions::OpenTabsUIDelegate::ForeignSessionFilter::
                          kPresentable)
                : std::vector<const sync_sessions::SyncedSession*>();
  if (sessions.empty()) {
    std::move(callback).Run(std::move(result),
                            CanShowCrossDeviceSignInPromo(/*has_tabs=*/false));
    return;
  }

  struct TabData {
    raw_ptr<const sessions::SessionTab> tab;
    std::string session_tag;
    std::string device_name;
  };

  std::vector<TabData> all_tabs;
  for (const sync_sessions::SyncedSession* session : sessions) {
    const std::string& session_tag = session->GetSessionTag();
    std::vector<const sessions::SessionTab*> tabs_in_session =
        open_tabs->GetForeignSessionTabs(session_tag);
    if (tabs_in_session.empty()) {
      continue;
    }

    for (const sessions::SessionTab* session_tab : tabs_in_session) {
      if (session_tab->navigations.empty()) {
        continue;
      }
      all_tabs.push_back({session_tab, session_tag, session->GetSessionName()});
    }
  }

  std::ranges::stable_sort(all_tabs, std::greater(), [](const TabData& data) {
    return GetTabTimestamp(*data.tab);
  });

  result.reserve(all_tabs.size());
  for (const auto& data : all_tabs) {
    const sessions::SessionTab* session_tab = data.tab;
    const sessions::SerializedNavigationEntry& current_navigation =
        session_tab->navigations.at(session_tab->normalized_navigation_index());

    auto tab_mojom = organizer_panel::mojom::ForeignTab::New();
    tab_mojom->session_tag = data.session_tag;
    tab_mojom->session_tab_id = session_tab->tab_id.id();
    std::string title = base::UTF16ToUTF8(current_navigation.title());
    if (title.empty()) {
      title = current_navigation.virtual_url().spec();
    }
    tab_mojom->title = title;
    tab_mojom->url = current_navigation.virtual_url();
    tab_mojom->last_active_elapsed_text =
        organizer_panel::GetLastActiveElapsedText(
            GetTabTimestamp(*session_tab));
    tab_mojom->device_name = data.device_name;

    result.push_back(std::move(tab_mojom));
  }

  const bool can_show_promo = CanShowCrossDeviceSignInPromo(!result.empty());
  std::move(callback).Run(std::move(result), can_show_promo);
}

void ForeignTabsPageHandler::ShowCrossDeviceSignInPromo() {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (!base::FeatureList::IsEnabled(switches::kCrossDeviceSigninFromDesktop) ||
      !base::FeatureList::IsEnabled(
          switches::kCrossDeviceSigninFromDesktopFollowup)) {
    return;
  }
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  if (auto* controller = OrganizerPanelController::From(browser)) {
    controller->SetCloseAction(
        OrganizerPanelCloseAction::kOpenCrossDevicePromo);
    controller->SetOrganizerVisible(false);
  }
  OpenSigninToPhoneQrCodeBubble(browser,
                                CrossDeviceSigninPromoEntryPoint::kForeignTabs,
                                base::DoNothing());
#endif
}

bool ForeignTabsPageHandler::CanShowCrossDeviceSignInPromo(bool has_tabs) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (has_tabs || !is_panel_visible_) {
    return false;
  }
  if (!can_show_cross_device_sign_in_promo_.has_value()) {
    can_show_cross_device_sign_in_promo_ =
        ShouldStartShowingCrossDeviceSigninPromo(
            CrossDeviceSigninPromoEntryPoint::kForeignTabs, profile_);
  }
  return *can_show_cross_device_sign_in_promo_;
#else
  return false;
#endif
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void ForeignTabsPageHandler::OnBrowserWindowInterfaceChanged() {
  organizer_panel_subscription_ = {};
  OnOrganizerPanelStateChanged(nullptr);
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  if (auto* panel_controller = OrganizerPanelController::From(browser)) {
    OnOrganizerPanelStateChanged(panel_controller);
    organizer_panel_subscription_ =
        panel_controller->RegisterOnStateChanged(base::BindRepeating(
            &ForeignTabsPageHandler::OnOrganizerPanelStateChanged,
            base::Unretained(this)));
  }
}

void ForeignTabsPageHandler::OnOrganizerPanelStateChanged(
    OrganizerPanelController* controller) {
  const bool is_visible = controller && controller->IsOrganizerPanelVisible();
  if (is_visible == is_panel_visible_) {
    return;
  }
  is_panel_visible_ = is_visible;
  if (!is_panel_visible_) {
    can_show_cross_device_sign_in_promo_.reset();
  }
}
#endif
