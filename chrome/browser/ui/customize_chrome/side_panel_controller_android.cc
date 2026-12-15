// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/customize_chrome/side_panel_controller_android.h"

#include <memory>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/process/kill.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/android/thin_webview/tab_thin_web_view_host.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_page_handler.h"
#include "chrome/common/webui_url_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace customize_chrome {

SidePanelControllerAndroid::PanelWebContentsObserver::PanelWebContentsObserver(
    SidePanelControllerAndroid* controller)
    : controller_(*controller) {}

SidePanelControllerAndroid::PanelWebContentsObserver::
    ~PanelWebContentsObserver() = default;

void SidePanelControllerAndroid::PanelWebContentsObserver::
    PrimaryMainFrameRenderProcessGone(base::TerminationStatus /*status*/) {
  controller_->PostClosePanelIfDead();
}

void SidePanelControllerAndroid::PanelWebContentsObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // A failed initial load, e.g. a renderer exit before commit, leaves the panel
  // blank.
  if (navigation_handle->IsInPrimaryMainFrame() &&
      !navigation_handle->IsSameDocument() &&
      !navigation_handle->HasCommitted() &&
      web_contents()->GetController().IsInitialNavigation()) {
    controller_->PostClosePanelIfDead();
  }
}

SidePanelControllerAndroid::SidePanelControllerAndroid(tabs::TabInterface& tab)
    : SidePanelControllerBase(tab),
      web_contents_host_(
          std::make_unique<thin_webview::android::TabThinWebViewHost>(tab)) {}

SidePanelControllerAndroid::~SidePanelControllerAndroid() = default;

void SidePanelControllerAndroid::OnCloseRequestedByWebUI() {
  // `web_contents_` stays loaded while its tab is in the background, where the
  // side panel may be showing Customize Chrome for another tab.
  if (tab_->IsActivated()) {
    CloseSidePanel();
  }
}

SidePanelNativeView SidePanelControllerAndroid::CreateCustomizeChromeView(
    SidePanelEntryScope& /*scope*/) {
  if (!web_contents_) {
    CreatePanelWebContents();
  }

  web_contents_host_->SetWebContents(web_contents_.get());
  auto j_view = web_contents_host_->GetView();
  return j_view ? std::make_unique<SidePanelNativeViewAndroid>(j_view)
                : nullptr;
}

void SidePanelControllerAndroid::OnEntryShown(SidePanelEntry* entry) {
  SidePanelControllerBase::OnEntryShown(entry);
  RecreatePanelIfDead();
}

void SidePanelControllerAndroid::OnEntryWillHide(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  if (!closing_for_renderer_exit_) {
    SidePanelControllerBase::OnEntryWillHide(entry, reason);
  }
}

void SidePanelControllerAndroid::OnEntryHidden(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  // The side panel keeps a replaced entry's view cached, and only drops it on
  // close without telling us, so release the page now too. No cached view means
  // the side panel just took it back to show Customize Chrome again.
  if (reason == SidePanelEntryHideReason::kSidePanelClosed ||
      (reason == SidePanelEntryHideReason::kReplaced && entry->CachedView())) {
    entry->ClearCachedView();
    web_contents_host_->SetWebContents(nullptr);
    ReleasePanelWebContents();
  }
  SidePanelControllerBase::OnEntryHidden(entry, reason);
}

void SidePanelControllerAndroid::OnVisibilityChanged(
    content::Visibility visibility) {
  SidePanelControllerBase::OnVisibilityChanged(visibility);
  // E.g. Chrome returning to the foreground.
  RecreatePanelIfDead();
}

void SidePanelControllerAndroid::CreatePanelWebContents() {
  content::WebContents::CreateParams params(tab_->GetProfile());
  web_contents_ = content::WebContents::Create(params);
  CustomizeChromePageHandler::SetCloseSidePanelCallback(
      web_contents_.get(),
      base::BindRepeating(&SidePanelControllerAndroid::OnCloseRequestedByWebUI,
                          weak_factory_.GetWeakPtr()));
  panel_observer_.Observe(web_contents_.get());
  web_contents_->GetController().LoadURL(
      GURL(chrome::kChromeUICustomizeChromeSidePanelURL), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
      /*extra_headers=*/std::string());
}

void SidePanelControllerAndroid::ReleasePanelWebContents() {
  panel_observer_.Observe(nullptr);
  weak_factory_.InvalidateWeakPtrs();
  // Deferred so synchronous close paths (e.g. the WebUI close button inside
  // the panel's own Mojo handler) unwind first.
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(web_contents_));
}

bool SidePanelControllerAndroid::IsDeadPanelVisible() const {
  content::WebContents* tab_contents = tab_->GetContents();
  // IsCustomizeChromeEntryShowing() only checks the entry key, which another
  // tab's panel may share. A null top-level window means TabThinWebViewHost
  // detached the view during reparenting. A load in flight may still recover.
  if (!web_contents_ || web_contents_->IsLoading() || !tab_contents ||
      tab_contents->GetVisibility() != content::Visibility::VISIBLE ||
      !tab_->IsActivated() || !IsCustomizeChromeEntryShowing() ||
      !web_contents_->GetTopLevelNativeWindow()) {
    return false;
  }
  // Not IsCrashed(), which is false for the NORMAL_TERMINATION that Android
  // reports for background kills. A failed initial load can leave a live but
  // blank document.
  return web_contents_->GetController().IsInitialNavigation() ||
         !web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive();
}

void SidePanelControllerAndroid::PostClosePanelIfDead() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SidePanelControllerAndroid::ClosePanelIfDead,
                                weak_factory_.GetWeakPtr()));
}

void SidePanelControllerAndroid::ClosePanelIfDead() {
  if (!IsDeadPanelVisible()) {
    return;
  }
  base::AutoReset<bool> closing(&closing_for_renderer_exit_, true);
  GetSidePanelUI()->Close(SidePanelEntryHideReason::kSidePanelClosed,
                          /*suppress_animations=*/true);
}

void SidePanelControllerAndroid::RecreatePanelIfDead() {
  if (!IsDeadPanelVisible()) {
    return;
  }
  // Unlike reloading the dead WebContents, a fresh one doesn't take focus from
  // the tab and also recovers a failed first load.
  ReleasePanelWebContents();
  CreatePanelWebContents();
  web_contents_host_->SetWebContents(web_contents_.get());
}

}  // namespace customize_chrome
