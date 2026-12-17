// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/web_modal/browser_window_modal_dialog_delegate.h"

#include "base/functional/bind.h"
#include "base/types/to_address.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/devtools/devtools_ui_controller.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/ui/browser_window.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/display/types/display_constants.h"
#include "url/origin.h"

DEFINE_USER_DATA(BrowserWindowModalDialogDelegate);

BrowserWindowModalDialogDelegate::BrowserWindowModalDialogDelegate(
    BrowserWindowInterface* browser)
    : browser_(browser),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {
  browser_->GetTabStripModel()->AddObserver(this);
}

BrowserWindowModalDialogDelegate::~BrowserWindowModalDialogDelegate() = default;

// static
BrowserWindowModalDialogDelegate* BrowserWindowModalDialogDelegate::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

void BrowserWindowModalDialogDelegate::SetWebContentsBlocked(
    content::WebContents* web_contents,
    bool blocked) {
  if (!blocked) {
    fullscreen_blocks_.erase(web_contents);
  }

  TabStripModel* tab_strip_model = browser_->GetTabStripModel();
  int index = tab_strip_model->GetIndexOfWebContents(web_contents);
  if (index == TabStripModel::kNoTab) {
    // The WebContents may no longer exist in the TabStripModel.
    // If the WebContents has a DevTools window, the call is meant for the
    // DevTools area.
    auto* devtools_ui_controller =
        DevtoolsUIController::From(base::to_address(browser_));
    if (devtools_ui_controller &&
        DevToolsWindow::AsDevToolsWindow(web_contents)) {
      devtools_ui_controller->SetDevtoolsScrimVisibility(web_contents, blocked);
    }
    return;
  }

  if (blocked) {
    // Defer exiting and blocking fullscreen to prevent synchronous window
    // management messages (e.g. direct WndProc calls on Windows) from
    // destroying the WebContents or callers while modal dialog presentation is
    // on the stack.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            &BrowserWindowModalDialogDelegate::DropFullscreenForSecurity,
            weak_ptr_factory_.GetWeakPtr(), web_contents->GetWeakPtr()));
  }

  tab_strip_model->SetTabBlocked(index, blocked);

  bool contents_is_active =
      tab_strip_model->GetActiveWebContents() == web_contents;
  // If the WebContents is the active tab in an active window and is being
  // unblocked, focus it to make sure that input works again.
  if (blocked || !contents_is_active) {
    return;
  }
  BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser_);
  web_modal::WebContentsModalDialogHost* const host =
      browser_window
          ? browser_window->GetWebContentsModalDialogHostFor(web_contents)
          : nullptr;
  if (host && host->ShouldActivateDialog()) {
    web_contents->Focus();
  }
}

void BrowserWindowModalDialogDelegate::DropFullscreenForSecurity(
    base::WeakPtr<content::WebContents> web_contents) {
  if (!web_contents) {
    return;
  }
  TabStripModel* tab_strip_model = browser_->GetTabStripModel();
  int index = tab_strip_model->GetIndexOfWebContents(web_contents.get());
  if (index == TabStripModel::kNoTab || !tab_strip_model->IsTabBlocked(index)) {
    return;
  }

  // Drop HTML fullscreen and prevent re-entry while a tab-modal dialog is
  // showing, to give users context for making informed decisions.
  // ForSecurityDropFullscreen() skips browser-fullscreen (more expressly
  // user-initiated) and fullscreen-within-tab (shows the browser frame).
  // Skip origins with the automatic fullscreen content setting granted.
  FullscreenController* const fullscreen_controller =
      ExclusiveAccessManager::From(browser_)->fullscreen_controller();
  content::FullscreenState fullscreen_state =
      fullscreen_controller->GetFullscreenState(web_contents.get());
  const url::Origin primary_origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  const url::Origin& origin =
      fullscreen_state.target_mode == content::FullscreenMode::kContent
          ? fullscreen_controller->requesting_origin()
          : primary_origin;
  const GURL url = origin.GetURL();
  const HostContentSettingsMap* const content_settings =
      HostContentSettingsMapFactory::GetForProfile(
          web_contents->GetBrowserContext());
  if (origin.opaque() || origin != primary_origin ||
      content_settings->GetContentSetting(
          url, url, ContentSettingsType::AUTOMATIC_FULLSCREEN) !=
          CONTENT_SETTING_ALLOW) {
    auto block =
        web_contents->ForSecurityDropFullscreen(display::kInvalidDisplayId);
    if (!block) {
      // `web_contents` was destroyed while exiting fullscreen.
      fullscreen_blocks_.erase(web_contents.get());
      return;
    }
    fullscreen_blocks_[web_contents.get()] = std::move(*block);
  }
}

web_modal::WebContentsModalDialogHost*
BrowserWindowModalDialogDelegate::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  // Use BrowserWindow::GetWebContentsModalDialogHostFor which handles both
  // tab and non-tab WebContents (e.g. DevTools) with correct fallback.
  return BrowserWindow::FromBrowser(browser_)->GetWebContentsModalDialogHostFor(
      web_contents);
}

void BrowserWindowModalDialogDelegate::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& contents : change.GetRemove()->contents) {
      fullscreen_blocks_.erase(contents.contents);
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    fullscreen_blocks_.erase(change.GetReplace()->old_contents);
  }
}

void BrowserWindowModalDialogDelegate::
    NotifyModalDialogsPositionRequiresUpdate() {
  BrowserWindow* browser_window = BrowserWindow::FromBrowser(browser_);
  // window is nullptr during browser startup.
  if (!browser_window) {
    return;
  }

  web_modal::WebContentsModalDialogHost* window_modal_host =
      browser_window->GetWebContentsModalDialogHost();
  CHECK(window_modal_host);
  window_modal_host->NotifyPositionRequiresUpdate();

  // Tab Modals.
  TabStripModel* tab_strip_model = browser_->GetTabStripModel();
  for (int i = 0; i < tab_strip_model->count(); ++i) {
    content::WebContents* web_contents = tab_strip_model->GetWebContentsAt(i);
    web_modal::WebContentsModalDialogHost* tab_modal_host =
        GetWebContentsModalDialogHost(web_contents);
    CHECK(tab_modal_host);
    tab_modal_host->NotifyPositionRequiresUpdate();
  }
}
