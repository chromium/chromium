// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows.mojom.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}  // namespace content

// Handles requests from the NTP Open Windows widget.
class OpenWindowPageHandler : public ntp::open_windows::mojom::PageHandler,
                              public BrowserCollectionObserver,
                              public TabListInterfaceObserver,
                              public content::WebContentsObserver {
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
  using WindowsChangedCallback =
      base::RepeatingCallback<void(std::vector<OpenWindow>)>;

  // `browser_collection` may be null (e.g., if unavailable for a profile).
  // `on_windows_changed` is invoked whenever open windows, tabs, or tab groups
  // change, if non-null.
  OpenWindowPageHandler(
      mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
          pending_page_handler,
      BrowserCollection* browser_collection,
      BrowserWindowGetter current_browser_getter,
      Profile* profile,
      content::WebContents* web_contents,
      WindowsChangedCallback on_windows_changed = base::NullCallback());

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
  class ActiveTabTitleObserver;
  class TabGroupObserver;

  std::vector<OpenWindow> BuildWindows(
      std::optional<tab_groups::TabGroupId> closing_group_id =
          std::nullopt) const;
  void NotifyWindowsChanged(
      std::optional<tab_groups::TabGroupId> closing_group_id = std::nullopt);
  void ObserveBrowser(BrowserWindowInterface* browser);
  bool UnobserveBrowser(BrowserWindowInterface* browser);
  void UpdateActiveTabObserver(TabListInterface* tab_list);
  void OnActiveTabTitleChanged();

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;
  void OnBrowserActivated(BrowserWindowInterface* browser) override;

  // TabListInterfaceObserver:
  void OnTabAdded(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int index) override;
  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) override;
  void OnTabRemoved(TabListInterface& tab_list,
                    tabs::TabInterface* tab,
                    TabRemovedReason removed_reason) override;
  void OnWebContentsReplaced(TabListInterface& tab_list,
                             tabs::TabInterface* tab,
                             content::WebContents* old_contents,
                             content::WebContents* new_contents) override;
  void OnTabListDestroyed(TabListInterface& tab_list) override;

  // content::WebContentsObserver:
  void OnVisibilityChanged(content::Visibility visibility) override;

  const raw_ptr<BrowserCollection> browser_collection_;
  BrowserWindowGetter current_browser_getter_;
  // Outlives `this`, which is owned by `NewTabPageMojoHandlers` and tied to
  // the `WebContents` lifetime.
  const raw_ptr<Profile> profile_;
  WindowsChangedCallback on_windows_changed_;
  mojo::Receiver<ntp::open_windows::mojom::PageHandler> page_handler_;
  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  base::ScopedMultiSourceObservation<TabListInterface, TabListInterfaceObserver>
      tab_list_observations_{this};
  base::flat_map<raw_ptr<TabListInterface>,
                 std::unique_ptr<ActiveTabTitleObserver>>
      active_tab_observers_;
  std::unique_ptr<TabGroupObserver> tab_group_observer_;
  bool has_pending_update_ = false;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGETS_OPEN_WINDOWS_OPEN_WINDOWS_PAGE_HANDLER_H_
