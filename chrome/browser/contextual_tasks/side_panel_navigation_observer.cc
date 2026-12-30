// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/side_panel_navigation_observer.h"

#include <optional>

#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace contextual_tasks {

SidePanelNavigationObserver::Delegate::~Delegate() = default;

void SidePanelNavigationObserver::Delegate::OnCommittedNavigation(
    content::NavigationHandle* navigation_handle) {}

void SidePanelNavigationObserver::Delegate::OnObservedWebContentsDestroyed() {}

SidePanelNavigationObserver::SidePanelNavigationObserver(Delegate* delegate)
    : delegate_(raw_ref<Delegate>::from_ptr(delegate)) {}

SidePanelNavigationObserver::~SidePanelNavigationObserver() = default;

void SidePanelNavigationObserver::SetWebContents(
    content::WebContents* web_contents) {
  ignore_next_stop_loading_for_about_blank_ = false;
  Observe(web_contents);
}

void SidePanelNavigationObserver::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    ignore_next_stop_loading_for_about_blank_ = true;
    return;
  }
  ignore_next_stop_loading_for_about_blank_ = false;

  UpdateGhostLoaderForPendingNavigation(url);
}

void SidePanelNavigationObserver::DidRedirectNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    return;
  }

  UpdateGhostLoaderForPendingNavigation(url);
}

void SidePanelNavigationObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  if (!navigation_handle->IsSameDocument()) {
    const GURL& url = navigation_handle->GetURL();
    if (url.is_empty() || url.IsAboutBlank()) {
      ignore_next_stop_loading_for_about_blank_ = true;
      return;
    }
  }

  BrowserWindowInterface* browser_window = delegate_->GetBrowserWindow();
  ContextualTasksUIBase* toolbar_ui = delegate_->GetToolbarUI();

  if (!navigation_handle->HasCommitted()) {
    if (!navigation_handle->IsSameDocument()) {
      UpdateToolbarStateFromWebContents(browser_window, web_contents(),
                                        toolbar_ui,
                                        /*use_last_committed_url=*/true);
      if (IsTaskWaitingForUrl(browser_window, web_contents())) {
        return;
      }
      delegate_->SetGhostLoaderVisible(false);
    }
    return;
  }

  if (navigation_handle->IsErrorPage()) {
    if (toolbar_ui) {
      toolbar_ui->SetIsAiPage(false);
      toolbar_ui->SetThreadTitle(std::nullopt);
      toolbar_ui->UpdateProfileIndicator(GURL());
    }
    if (IsTaskWaitingForUrl(browser_window, web_contents())) {
      return;
    }
    delegate_->SetGhostLoaderVisible(false);
    return;
  }

  if (!toolbar_ui) {
    return;
  }

  UpdateToolbarStateFromWebContents(browser_window, web_contents(), toolbar_ui,
                                    /*use_last_committed_url=*/true);
  toolbar_ui->MaybeTriggerPinningPromo();
  delegate_->OnCommittedNavigation(navigation_handle);
}

void SidePanelNavigationObserver::DidFirstVisuallyNonEmptyPaint() {
#if BUILDFLAG(IS_ANDROID)
  if (IsTaskWaitingForUrl(delegate_->GetBrowserWindow(), web_contents())) {
    return;
  }
#endif
  if (web_contents()) {
    const GURL& visible_url = web_contents()->GetVisibleURL();
    const GURL& committed_url = web_contents()->GetLastCommittedURL();
    if (visible_url.is_empty() || visible_url.IsAboutBlank() ||
        committed_url.IsAboutBlank()) {
      return;
    }
  }
  delegate_->SetGhostLoaderVisible(false);
}

void SidePanelNavigationObserver::DidStopLoading() {
  if (ignore_next_stop_loading_for_about_blank_) {
    ignore_next_stop_loading_for_about_blank_ = false;
    return;
  }
  if (IsTaskWaitingForUrl(delegate_->GetBrowserWindow(), web_contents())) {
    return;
  }
  if (web_contents() &&
      (web_contents()->IsLoading() ||
       web_contents()->GetLastCommittedURL().IsAboutBlank())) {
    return;
  }
  delegate_->SetGhostLoaderVisible(false);
}

void SidePanelNavigationObserver::WebContentsDestroyed() {
  Observe(nullptr);
  delegate_->OnObservedWebContentsDestroyed();
}

void SidePanelNavigationObserver::UpdateGhostLoaderForPendingNavigation(
    const GURL& url) {
  BrowserWindowInterface* browser_window = delegate_->GetBrowserWindow();
  if (!browser_window || !browser_window->GetProfile()) {
    return;
  }
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window->GetProfile());
  if (!ui_service) {
    return;
  }

  if (ui_service->IsAiUrl(url)) {
    delegate_->SetGhostLoaderVisible(false);
  } else if (ui_service->CanUrlCommitInSidePanel(url)) {
    delegate_->SetGhostLoaderVisible(true);
    if (auto* toolbar_ui = delegate_->GetToolbarUI()) {
      toolbar_ui->SetIsAiPage(false);
      toolbar_ui->SetThreadTitle(std::nullopt);
    }
  }
}

}  // namespace contextual_tasks
