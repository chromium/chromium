// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_

#include <cstdint>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed.mojom.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace sessions {
class LiveTabContext;
}  // namespace sessions

// Retrieves recently closed tabs and normal windows from `TabRestoreService`
// and pushes updates to the NTP recently closed widget.
class RecentlyClosedPageHandler
    : public ntp::recently_closed::mojom::PageHandler,
      public sessions::TabRestoreServiceObserver {
 public:
  using LiveTabContextGetter =
      base::RepeatingCallback<sessions::LiveTabContext*()>;

  // `tab_restore_service` may be null (e.g., for off-the-record or guest
  // profiles).
  RecentlyClosedPageHandler(
      mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>
          pending_page_handler,
      mojo::PendingRemote<ntp::recently_closed::mojom::Page> pending_page,
      sessions::TabRestoreService* tab_restore_service,
      LiveTabContextGetter live_tab_context_getter);

  RecentlyClosedPageHandler(const RecentlyClosedPageHandler&) = delete;
  RecentlyClosedPageHandler& operator=(const RecentlyClosedPageHandler&) =
      delete;

  ~RecentlyClosedPageHandler() override;

  // ntp::recently_closed::mojom::PageHandler:
  void UpdateRecentlyClosedEntries() override;
  void RestoreEntry(int32_t session_id, RestoreEntryCallback callback) override;

 private:
  std::vector<ntp::recently_closed::mojom::RecentlyClosedEntryPtr>
  BuildEntries() const;
  void SetEntries();

  // sessions::TabRestoreServiceObserver:
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;

  raw_ptr<sessions::TabRestoreService> tab_restore_service_;
  mojo::Remote<ntp::recently_closed::mojom::Page> page_;
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      tab_restore_service_observation_{this};
  LiveTabContextGetter live_tab_context_getter_;
  mojo::Receiver<ntp::recently_closed::mojom::PageHandler> page_handler_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_RECENTLY_CLOSED_RECENTLY_CLOSED_PAGE_HANDLER_H_
