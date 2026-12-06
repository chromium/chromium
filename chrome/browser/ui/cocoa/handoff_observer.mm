// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/cocoa/handoff_observer.h"

#include "base/check.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"

HandoffObserver::HandoffObserver(NSObject<HandoffObserverDelegate>* delegate)
    : delegate_(delegate) {
  CHECK(delegate_, base::NotFatalUntil::M162);
  auto* const browser_collection = GlobalBrowserCollection::GetInstance();
  browser_collection_observation_.Observe(browser_collection);
  SetActiveBrowser(browser_collection->GetLastActiveBrowser());
}

HandoffObserver::~HandoffObserver() {
  SetActiveBrowser(nullptr);
}

void HandoffObserver::OnBrowserActivated(BrowserWindowInterface* browser) {
  SetActiveBrowser(browser);
  [delegate_ handoffContentsChanged:GetActiveWebContents()];
}

void HandoffObserver::OnBrowserClosed(BrowserWindowInterface* removed_browser) {
  if (active_browser_ != removed_browser) {
    return;
  }

  SetActiveBrowser(
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser());
  [delegate_ handoffContentsChanged:GetActiveWebContents()];
}

void HandoffObserver::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (tab_strip_model->empty() || !selection.active_tab_changed()) {
    return;
  }

  tabs::TabInterface* const new_tab = selection.new_state.active_tab();
  StartObservingWebContents(new_tab ? new_tab->GetContents() : nullptr);
  [delegate_ handoffContentsChanged:GetActiveWebContents()];
}

void HandoffObserver::PrimaryPageChanged(content::Page& page) {
  [delegate_ handoffContentsChanged:GetActiveWebContents()];
}

void HandoffObserver::TitleWasSet(content::NavigationEntry* entry) {
  [delegate_ handoffContentsChanged:GetActiveWebContents()];
}

void HandoffObserver::SetActiveBrowser(BrowserWindowInterface* active_browser) {
  if (active_browser == active_browser_) {
    return;
  }

  if (active_browser_) {
    active_browser_->GetTabStripModel()->RemoveObserver(this);
    StopObservingWebContents();
  }

  active_browser_ = active_browser;

  if (active_browser_) {
    active_browser_->GetTabStripModel()->AddObserver(this);
    content::WebContents* web_contents = GetActiveWebContents();
    if (web_contents) {
      StartObservingWebContents(web_contents);
    }
  }
}

void HandoffObserver::StartObservingWebContents(
    content::WebContents* web_contents) {
  CHECK(web_contents, base::NotFatalUntil::M162);
  Observe(web_contents);
}

void HandoffObserver::StopObservingWebContents() {
  Observe(nullptr);
}

content::WebContents* HandoffObserver::GetActiveWebContents() {
  if (!active_browser_) {
    return nullptr;
  }

  return active_browser_->GetTabStripModel()->GetActiveWebContents();
}
