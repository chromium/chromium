// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_desktop.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_platform_delegate.h"
#include "chrome/browser/ui/webui/managed_ui_handler.h"
#include "chrome/browser/ui/webui/page_not_available_for_guest/page_not_available_for_guest_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"

namespace {

class BookmarksUIPlatformDelegateDesktop : public BookmarksUIPlatformDelegate {
 public:
  explicit BookmarksUIPlatformDelegateDesktop(content::WebUI* web_ui)
      : web_ui_(web_ui) {}

  BookmarksUIPlatformDelegateDesktop(
      const BookmarksUIPlatformDelegateDesktop&) = delete;
  BookmarksUIPlatformDelegateDesktop& operator=(
      const BookmarksUIPlatformDelegateDesktop&) = delete;

  ~BookmarksUIPlatformDelegateDesktop() override = default;

  // BookmarksUIPlatformDelegate:
  void PopulateDataSource(content::WebUIDataSource* source) override {
    source->AddLocalizedString("uploadBookmarkButtonTitle",
                               IDS_BOOKMARK_MOVE_TO_ACCOUNT_ICON_TOOLTIP);
    source->AddBoolean("canUseClipboard", true);
    source->AddBoolean("canOpenInSplitView", true);
    source->AddBoolean("canSortBookmarks", true);
    source->AddBoolean("canImportExportBookmarks", true);
  }

  void InitializeHandlers(content::WebUIDataSource* source) override {
    ManagedUIHandler::Initialize(web_ui_, source);
    web_ui_->AddMessageHandler(
        std::make_unique<BookmarksMessageHandlerDesktop>());
  }

 private:
  const raw_ptr<content::WebUI> web_ui_;
};

}  // namespace

// static
std::unique_ptr<BookmarksUIPlatformDelegate>
BookmarksUIPlatformDelegate::Create(content::WebUI* web_ui) {
  return std::make_unique<BookmarksUIPlatformDelegateDesktop>(web_ui);
}

// static
bool BookmarksUIPlatformDelegate::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return true;
}

// static
std::unique_ptr<content::WebUIController>
BookmarksUIPlatformDelegate::CreateWebUIController(content::WebUI* web_ui,
                                                   const GURL& url) {
  Profile* profile = Profile::FromWebUI(web_ui);
  if (profile->IsGuestSession()) {
    return std::make_unique<PageNotAvailableForGuestUI>(
        web_ui, chrome::kChromeUIBookmarksHost);
  }
  return std::make_unique<BookmarksUI>(web_ui);
}
