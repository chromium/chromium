// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows_page_handler.h"

#include <utility>

#include "base/check.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"  // nogncheck
#else
#include "chrome/browser/ui/browser_commands.h"
#endif

OpenWindowPageHandler::OpenWindowPageHandler(
    mojo::PendingReceiver<ntp::open_windows::mojom::PageHandler>
        pending_page_handler,
    Profile* profile)
    : profile_(profile), page_handler_(this, std::move(pending_page_handler)) {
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
