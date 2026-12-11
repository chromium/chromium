// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_

#include <vector>

#include "base/memory/raw_ptr.h"

namespace sessions {
class TabRestoreService;
namespace tab_restore {
struct Entry;
}  // namespace tab_restore
}  // namespace sessions

// Retrieves recently closed tabs and normal windows from `TabRestoreService`
// for the NTP recently closed widget.
class RecentlyClosedPageHandler {
 public:
  // `tab_restore_service` may be null (e.g., for off-the-record or guest
  // profiles).
  explicit RecentlyClosedPageHandler(
      sessions::TabRestoreService* tab_restore_service);

  RecentlyClosedPageHandler(const RecentlyClosedPageHandler&) = delete;
  RecentlyClosedPageHandler& operator=(const RecentlyClosedPageHandler&) =
      delete;

  ~RecentlyClosedPageHandler();

  // Returns non-owning pointers to non-empty `TAB` and `TYPE_NORMAL` `WINDOW`
  // entries closed within the last hour, preserving the
  // most-recently-closed-first order of `TabRestoreService::entries()`.
  std::vector<const sessions::tab_restore::Entry*> GetRecentlyClosedEntries()
      const;

 private:
  raw_ptr<sessions::TabRestoreService> const tab_restore_service_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_
