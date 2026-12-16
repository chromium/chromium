// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_CHROME_SHORTCUTS_CHROME_SHORTCUTS_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_CHROME_SHORTCUTS_CHROME_SHORTCUTS_PAGE_HANDLER_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/new_tab_page/modules/chrome_shortcuts/chrome_shortcuts.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}  // namespace content

class ChromeShortcutsPageHandler
    : public ntp::chrome_shortcuts::mojom::PageHandler {
 public:
  using OpenChromePageCallback = base::RepeatingCallback<void(
      BrowserWindowInterface*,
      ntp::chrome_shortcuts::mojom::ChromeShortcutType)>;

  ChromeShortcutsPageHandler(
      mojo::PendingReceiver<ntp::chrome_shortcuts::mojom::PageHandler>
          pending_page_handler,
      content::WebContents* web_contents,
      OpenChromePageCallback open_chrome_page_callback = {});
  ~ChromeShortcutsPageHandler() override;

  ChromeShortcutsPageHandler(const ChromeShortcutsPageHandler&) = delete;
  ChromeShortcutsPageHandler& operator=(const ChromeShortcutsPageHandler&) =
      delete;

  // ntp::chrome_shortcuts::mojom::PageHandler:
  void GetShortcuts(GetShortcutsCallback callback) override;
  void SetEnabledShortcuts(
      const std::vector<ntp::chrome_shortcuts::mojom::ChromeShortcutType>&
          types,
      SetEnabledShortcutsCallback callback) override;
  void ResetShortcuts(ResetShortcutsCallback callback) override;
  void OpenShortcut(
      ntp::chrome_shortcuts::mojom::ChromeShortcutType type) override;

 private:
  std::vector<ntp::chrome_shortcuts::mojom::ChromeShortcutPtr> BuildShortcuts()
      const;
  base::flat_set<ntp::chrome_shortcuts::mojom::ChromeShortcutType>
  GetEnabledShortcutTypes() const;
  std::optional<uint32_t> GetItemCountForShortcut(
      ntp::chrome_shortcuts::mojom::ChromeShortcutType type) const;
  std::optional<uint32_t> GetBookmarkCount() const;
  std::optional<uint32_t> GetReadingListUnreadCount() const;
  std::optional<uint32_t> GetRecentTabsCount() const;
  std::optional<uint32_t> GetDownloadsCount() const;

  const raw_ptr<content::WebContents> web_contents_;
  const raw_ptr<Profile> profile_;
  OpenChromePageCallback open_chrome_page_callback_;
  mojo::Receiver<ntp::chrome_shortcuts::mojom::PageHandler> page_handler_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_CHROME_SHORTCUTS_CHROME_SHORTCUTS_PAGE_HANDLER_H_
