// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_platform_delegate.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_android.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_helper_android.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"

namespace {

class BookmarksUIPlatformDelegateAndroid : public BookmarksUIPlatformDelegate {
 public:
  explicit BookmarksUIPlatformDelegateAndroid(content::WebUI* web_ui)
      : web_ui_(web_ui) {}

  BookmarksUIPlatformDelegateAndroid(
      const BookmarksUIPlatformDelegateAndroid&) = delete;
  BookmarksUIPlatformDelegateAndroid& operator=(
      const BookmarksUIPlatformDelegateAndroid&) = delete;

  ~BookmarksUIPlatformDelegateAndroid() override = default;

  // BookmarksUIPlatformDelegate:
  void PopulateDataSource(content::WebUIDataSource* source) override {
    // Managed UI is handled natively on Android, so provide placeholder
    // loadTimeData keys for `<managed-footnote>`. Also provide an empty
    // `uploadBookmarkButtonTitle` placeholder for `item.html.ts` template
    // replacement since per-item upload is excluded on Android.
    source->AddString("managedByIcon", "");
    source->AddBoolean("isManaged", false);
    source->AddString("uploadBookmarkButtonTitle", "");
    // TODO(crbug.com/573205576): Implement clipboard, sort, and import/export
    // commands on Android. Split view is unsupported on Android.
    source->AddBoolean("canUseClipboard", false);
    source->AddBoolean("canOpenInSplitView", false);
    source->AddBoolean("canSortBookmarks", false);
    source->AddBoolean("canImportExportBookmarks", false);
  }

  void InitializeHandlers(content::WebUIDataSource* source) override {
    // Managed UI is handled natively on Android; ignore `observeManagedUI`
    // messages sent unconditionally by `<managed-footnote>`.
    web_ui_->RegisterMessageCallback("observeManagedUI", base::DoNothing());
    web_ui_->AddMessageHandler(
        std::make_unique<BookmarksMessageHandlerAndroid>());
  }

  void BindBookmarksService(
      mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService> receiver)
      override {
    if (!bookmarks_service_holder_) {
      bookmarks_service_holder_ =
          std::make_unique<bookmarks::BookmarksServiceHolder>(
              Profile::FromWebUI(web_ui_));
    }
    bookmarks_service_holder_->Accept(std::move(receiver));
  }

 private:
  const raw_ptr<content::WebUI> web_ui_;
  // Holds the per-WebUI `BookmarksService` Mojo implementation on Android
  // (whereas non-Android uses the window-scoped `BookmarksServiceFeature`).
  std::unique_ptr<bookmarks::BookmarksServiceHolder> bookmarks_service_holder_;
};

}  // namespace

// static
std::unique_ptr<BookmarksUIPlatformDelegate>
BookmarksUIPlatformDelegate::Create(content::WebUI* web_ui) {
  return std::make_unique<BookmarksUIPlatformDelegateAndroid>(web_ui);
}

// static
bool BookmarksUIPlatformDelegate::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // LINT.IfChange(UseWebUiBookmarksAndroid)
  // `enable_webui_bookmarks` controls compile-time inclusion on Desktop
  // Android, while this feature flag gates runtime activation. Guest profiles
  // are excluded because `BookmarksMessageHandler::OnJavascriptAllowed()`
  // `CHECK`s `!profile->IsGuestSession()`.
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return base::FeatureList::IsEnabled(
             chrome::android::kUseWebUiBookmarksAndroid) &&
         profile && !profile->IsGuestSession();
  // LINT.ThenChange(//chrome/browser/android/ntp/new_tab_page_url_handler.cc:UseWebUiBookmarksAndroid)
}

// static
std::unique_ptr<content::WebUIController>
BookmarksUIPlatformDelegate::CreateWebUIController(content::WebUI* web_ui,
                                                   const GURL& url) {
  Profile* profile = Profile::FromWebUI(web_ui);
  CHECK(profile && !profile->IsGuestSession());
  return std::make_unique<BookmarksUI>(web_ui);
}
