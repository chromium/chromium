// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed_page_handler.h"

#include <string>
#include <utility>
#include <vector>

#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/grit/generated_resources.h"
#include "components/search/ntp_features.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace {

std::string EntryTimeClosedToString(base::TimeDelta elapsed) {
  if (elapsed < base::Minutes(1)) {
    return l10n_util::GetStringUTF8(IDS_NTP_WIDGET_RECENTLY_CLOSED_JUST_NOW);
  }
  return l10n_util::GetPluralStringFUTF8(
      IDS_NTP_WIDGET_RECENTLY_CLOSED_MINUTES_AGO,
      base::saturated_cast<int>(elapsed.InMinutes()));
}

}  // namespace

RecentlyClosedPageHandler::RecentlyClosedPageHandler(
    mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>
        pending_page_handler,
    mojo::PendingRemote<ntp::recently_closed::mojom::Page> pending_page,
    sessions::TabRestoreService* tab_restore_service,
    LiveTabContextGetter live_tab_context_getter)
    : tab_restore_service_(tab_restore_service),
      page_(std::move(pending_page)),
      live_tab_context_getter_(std::move(live_tab_context_getter)),
      page_handler_(this, std::move(pending_page_handler)) {
  if (tab_restore_service_) {
    tab_restore_service_observation_.Observe(tab_restore_service_);
  }
}

RecentlyClosedPageHandler::~RecentlyClosedPageHandler() = default;

void RecentlyClosedPageHandler::UpdateRecentlyClosedEntries() {
  if (tab_restore_service_ && !tab_restore_service_->IsLoaded()) {
    tab_restore_service_->LoadTabsFromLastSession();
  }
  SetEntries();
}

std::vector<ntp::recently_closed::mojom::RecentlyClosedEntryPtr>
RecentlyClosedPageHandler::BuildEntries() const {
  std::vector<ntp::recently_closed::mojom::RecentlyClosedEntryPtr> results;
  if (!tab_restore_service_) {
    return results;
  }

  const base::Time now = base::Time::Now();
  const base::Time cutoff =
      now - ntp_features::kNtpRecentlyClosedMaxTimeParam.Get();

  // Scan all entries without breaking early in case an entry has a null or
  // out-of-order timestamp.
  for (const auto& entry : tab_restore_service_->entries()) {
    if (entry->timestamp.is_null() || entry->timestamp < cutoff) {
      continue;
    }

    switch (entry->type) {
      case sessions::tab_restore::Type::TAB: {
        const auto* tab =
            static_cast<const sessions::tab_restore::Tab*>(entry.get());
        if (tab->navigations.empty()) {
          break;
        }
        const sessions::SerializedNavigationEntry& nav =
            tab->navigations[tab->normalized_navigation_index()];
        if (!nav.virtual_url().is_valid()) {
          break;
        }
        auto item = ntp::recently_closed::mojom::RecentlyClosedEntry::New();
        item->session_id = entry->id.id();
        item->type = ntp::recently_closed::mojom::EntryType::kTab;
        item->url = nav.virtual_url();
        item->title = nav.title().empty() ? nav.virtual_url().spec()
                                          : base::UTF16ToUTF8(nav.title());
        item->time_since_closed_text =
            EntryTimeClosedToString(now - entry->timestamp);
        results.push_back(std::move(item));
        break;
      }
      case sessions::tab_restore::Type::WINDOW: {
        const auto* window =
            static_cast<const sessions::tab_restore::Window*>(entry.get());
        if (window->window_type == sessions::SessionWindow::TYPE_NORMAL &&
            !window->tabs.empty()) {
          auto item = ntp::recently_closed::mojom::RecentlyClosedEntry::New();
          item->session_id = entry->id.id();
          item->type = ntp::recently_closed::mojom::EntryType::kWindow;
          item->title = l10n_util::GetPluralStringFUTF8(
              IDS_NTP_WIDGET_RECENTLY_CLOSED_WINDOW_TITLE,
              base::saturated_cast<int>(window->tabs.size()));
          item->time_since_closed_text =
              EntryTimeClosedToString(now - entry->timestamp);
          results.push_back(std::move(item));
        }
        break;
      }
      default:
        break;
    }
  }

  return results;
}

void RecentlyClosedPageHandler::SetEntries() {
  page_->SetRecentlyClosedEntries(BuildEntries());
}

void RecentlyClosedPageHandler::TabRestoreServiceChanged(
    sessions::TabRestoreService* service) {
  SetEntries();
}

void RecentlyClosedPageHandler::TabRestoreServiceDestroyed(
    sessions::TabRestoreService* service) {
  tab_restore_service_observation_.Reset();
  tab_restore_service_ = nullptr;
}

void RecentlyClosedPageHandler::RestoreEntry(int32_t session_id,
                                             RestoreEntryCallback callback) {
  const SessionID id = SessionID::FromSerializedValue(session_id);
  if (!tab_restore_service_ || !id.is_valid()) {
    std::move(callback).Run(false);
    return;
  }

  sessions::LiveTabContext* context =
      live_tab_context_getter_ ? live_tab_context_getter_.Run() : nullptr;
  if (!context) {
    std::move(callback).Run(false);
    return;
  }

  using RestoreResult = sessions::TabRestoreService::RestoreResult;
  const RestoreResult result = tab_restore_service_->RestoreEntryById(
      context, id, ui::mojom::WindowOpenDisposition::kUnknown);
  std::move(callback).Run(result.status == RestoreResult::Status::kRestored);
}
