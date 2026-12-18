// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class Profile;

// Handles requests from the NTP Open Windows widget.
class OpenWindowPageHandler : public ntp::open_windows::mojom::PageHandler {
 public:
  OpenWindowPageHandler(
      mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
          pending_page_handler,
      Profile* profile);

  OpenWindowPageHandler(const OpenWindowPageHandler&) = delete;
  OpenWindowPageHandler& operator=(const OpenWindowPageHandler&) = delete;

  ~OpenWindowPageHandler() override;

  // ntp::open_windows::mojom::PageHandler:
  void OpenNewWindow() override;

 private:
  // Outlives `this`, which is owned by `NewTabPageMojoHandlers` and tied to
  // the `WebContents` lifetime.
  const raw_ptr<Profile> profile_;
  mojo::Receiver<ntp::open_windows::mojom::PageHandler> page_handler_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
