// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_PLATFORM_DELEGATE_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_PLATFORM_DELEGATE_H_

#include <memory>

#include "components/browser_apis/bookmarks/bookmarks_api.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

class GURL;

namespace content {
class BrowserContext;
class WebUI;
class WebUIController;
class WebUIDataSource;
}  // namespace content

// Encapsulates platform-specific (Android vs. Desktop) setup and service
// binding for `BookmarksUI` and `BookmarksUIConfig`.
class BookmarksUIPlatformDelegate {
 public:
  virtual ~BookmarksUIPlatformDelegate() = default;

  // Creates the platform-specific delegate instance for `web_ui`.
  static std::unique_ptr<BookmarksUIPlatformDelegate> Create(
      content::WebUI* web_ui);

  // Returns whether `BookmarksUI` should be enabled for `browser_context`.
  // Implementations must ensure Guest profiles never reach `BookmarksUI`
  // (either by returning false here or by returning a fallback controller such
  // as `PageNotAvailableForGuestUI` from `CreateWebUIController()`), because
  // `BookmarksMessageHandler::OnJavascriptAllowed()` `CHECK`s
  // `!profile->IsGuestSession()`.
  static bool IsWebUIEnabled(content::BrowserContext* browser_context);

  // Creates the `WebUIController` for `chrome://bookmarks` (e.g., returning
  // `PageNotAvailableForGuestUI` in desktop guest sessions). Must not return
  // `BookmarksUI` for Guest profiles.
  static std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url);

  // Populates platform-specific strings and load-time data on `source`.
  // Every platform implementation must supply:
  // - `"uploadBookmarkButtonTitle"` (e.g., `""` when single-bookmark upload is
  //   unsupported) while `chrome/browser/resources/bookmarks/item.html.ts`
  //   unconditionally references `$i18n{uploadBookmarkButtonTitle}`.
  // - Command capability booleans (`"canUseClipboard"`, `"canOpenInSplitView"`,
  //   `"canSortBookmarks"`, `"canImportExportBookmarks"`) read by
  //   `chrome/browser/resources/bookmarks/command_manager.ts`.
  virtual void PopulateDataSource(content::WebUIDataSource* source) = 0;

  // Initializes platform-specific WebUI handlers (e.g., `ManagedUIHandler` and
  // the platform-specific `BookmarksMessageHandler`).
  virtual void InitializeHandlers(content::WebUIDataSource* source) = 0;

  // Binds an incoming `BookmarksService` Mojo receiver using the platform's
  // service lifecycle.
  virtual void BindBookmarksService(
      mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService>
          receiver) = 0;
};

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_PLATFORM_DELEGATE_H_
