// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed_page_handler.h"

#include "base/time/time.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"

namespace {

// Maximum time window for recently closed entries.
constexpr base::TimeDelta kRecentlyClosedMaxTime = base::Hours(1);

}  // namespace

RecentlyClosedPageHandler::RecentlyClosedPageHandler(
    sessions::TabRestoreService* tab_restore_service)
    : tab_restore_service_(tab_restore_service) {}

RecentlyClosedPageHandler::~RecentlyClosedPageHandler() = default;

std::vector<const sessions::tab_restore::Entry*>
RecentlyClosedPageHandler::GetRecentlyClosedEntries() const {
  if (!tab_restore_service_) {
    return {};
  }

  const base::Time cutoff = base::Time::Now() - kRecentlyClosedMaxTime;
  std::vector<const sessions::tab_restore::Entry*> results;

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
        if (!tab->navigations.empty()) {
          results.push_back(entry.get());
        }
        break;
      }
      case sessions::tab_restore::Type::WINDOW: {
        const auto* window =
            static_cast<const sessions::tab_restore::Window*>(entry.get());
        if (window->window_type == sessions::SessionWindow::TYPE_NORMAL &&
            !window->tabs.empty()) {
          results.push_back(entry.get());
        }
        break;
      }
      default:
        break;
    }
  }

  return results;
}
