// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows.mojom.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class BrowserWindowInterface;
class Profile;

// Handles requests from the NTP Open Windows widget.
class OpenWindowPageHandler : public ntp::open_windows::mojom::PageHandler {
 public:
  struct OpenWindow {
    // "This window" when `is_current` is true; otherwise, user-defined window
    // title if named (not available on Android Desktop), or active tab title.
    std::string title;
    // Number of open tabs in the window.
    int tab_count = 0;
    // Number of open tab groups in the window.
    int group_count = 0;
    // Whether this window hosts the New Tab Page displaying the widget.
    bool is_current = false;

    bool operator==(const OpenWindow&) const = default;
  };

  using BrowserWindowGetter =
      base::RepeatingCallback<BrowserWindowInterface*()>;

  // `browser_collection` may be null (e.g., if unavailable for a profile).
  OpenWindowPageHandler(
      mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
          pending_page_handler,
      BrowserCollection* browser_collection,
      BrowserWindowGetter current_browser_getter,
      Profile* profile);

  OpenWindowPageHandler(const OpenWindowPageHandler&) = delete;
  OpenWindowPageHandler& operator=(const OpenWindowPageHandler&) = delete;

  ~OpenWindowPageHandler() override;

  // ntp::open_windows::mojom::PageHandler:
  void OpenNewWindow() override;

  // Returns the current profile's open normal browser windows, with the
  // hosting window first followed by other windows ordered from most recently
  // to least recently active.
  std::vector<OpenWindow> GetOpenWindows() const;

 private:
  const raw_ptr<BrowserCollection> browser_collection_;
  BrowserWindowGetter current_browser_getter_;
  // Outlives `this`, which is owned by `NewTabPageMojoHandlers` and tied to
  // the `WebContents` lifetime.
  const raw_ptr<Profile> profile_;
  mojo::Receiver<ntp::open_windows::mojom::PageHandler> page_handler_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
