// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows_page_handler.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"  // nogncheck
#else
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#endif

namespace {

bool IsEligibleWindow(const BrowserWindowInterface* browser) {
  return browser &&
         browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
         !browser->IsDeleteScheduled();
}

// Returns the display title for `browser`. Always returns "This window" for the
// hosting window; otherwise a user-defined window title takes precedence over
// the active tab's title via `WindowMetadataController` (not available on
// Android Desktop), falling back to the active tab's title.
std::string GetWindowTitle(BrowserWindowInterface* browser,
                           TabListInterface* tab_list,
                           bool is_current) {
  if (is_current) {
    return l10n_util::GetStringUTF8(
        IDS_NTP_WIDGET_OPEN_WINDOWS_CURRENT_WINDOW_TITLE);
  }
#if !BUILDFLAG(IS_ANDROID)
  if (const auto* metadata = WindowMetadataController::From(browser)) {
    return base::UTF16ToUTF8(
        metadata->GetWindowTitleForCurrentTab(/*include_app_name=*/false));
  }
#endif
  if (tabs::TabInterface* active_tab = tab_list->GetActiveTab();
      active_tab && active_tab->GetContents()) {
    return base::UTF16ToUTF8(active_tab->GetContents()->GetTitle());
  }
  return std::string();
}

}  // namespace

OpenWindowPageHandler::OpenWindowPageHandler(
    mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
        pending_page_handler,
    BrowserCollection* browser_collection,
    BrowserWindowGetter current_browser_getter,
    Profile* profile)
    : browser_collection_(browser_collection),
      current_browser_getter_(std::move(current_browser_getter)),
      profile_(profile),
      page_handler_(this, std::move(pending_page_handler)) {
  CHECK(profile_);
}

OpenWindowPageHandler::~OpenWindowPageHandler() = default;

void OpenWindowPageHandler::OpenNewWindow() {
#if BUILDFLAG(IS_ANDROID)
  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_NORMAL,
                                   profile_, /*from_user_gesture=*/true);
  CreateBrowserWindow(std::move(params), base::DoNothing());
#else
  chrome::NewEmptyWindow(profile_);
#endif
}

std::vector<OpenWindowPageHandler::OpenWindow>
OpenWindowPageHandler::GetOpenWindows() const {
  std::vector<OpenWindow> results;
  if (!browser_collection_) {
    return results;
  }

  BrowserWindowInterface* current_browser =
      current_browser_getter_ ? current_browser_getter_.Run() : nullptr;

  std::optional<OpenWindow> current_window;
  std::vector<OpenWindow> other_windows;

  browser_collection_->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!IsEligibleWindow(browser)) {
          return true;
        }
        TabListInterface* tab_list = TabListInterface::From(browser);
        if (!tab_list || tab_list->GetTabCount() == 0) {
          return true;
        }

        const bool is_current = (browser == current_browser);
        OpenWindow item;
        item.title = GetWindowTitle(browser, tab_list, is_current);
        item.tab_count = tab_list->GetTabCount();
        item.group_count = static_cast<int>(tab_list->ListTabGroups().size());
        item.is_current = is_current;

        if (is_current) {
          current_window = std::move(item);
        } else {
          other_windows.push_back(std::move(item));
        }
        return true;
      },
      BrowserCollection::Order::kActivation);

  results.reserve((current_window ? 1 : 0) + other_windows.size());
  if (current_window) {
    results.push_back(std::move(*current_window));
  }
  for (auto& window : other_windows) {
    results.push_back(std::move(window));
  }
  return results;
}
