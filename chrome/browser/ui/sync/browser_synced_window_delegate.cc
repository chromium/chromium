// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/sync/browser_synced_window_delegate.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/sync/browser_synced_tab_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/sessions/core/session_id.h"
#include "components/sync/base/features.h"
#include "components/tabs/public/tab_interface.h"

namespace {

// Resets the cached last-active time of `contents`' tab, if `contents` is
// non-null and belongs to a tab.
void ResetTabCachedLastActiveTimeForContents(content::WebContents* contents) {
  tabs::TabInterface* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  BrowserSyncedTabDelegate* delegate =
      tab ? BrowserSyncedTabDelegate::From(tab) : nullptr;
  if (delegate) {
    delegate->ResetCachedLastActiveTime();
  }
}

}  // namespace

DEFINE_USER_DATA(BrowserSyncedWindowDelegate);

// static
BrowserSyncedWindowDelegate* BrowserSyncedWindowDelegate::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

BrowserSyncedWindowDelegate::BrowserSyncedWindowDelegate(
    BrowserWindowInterface* browser,
    TabStripModel* tab_strip_model,
    SessionID session_id,
    BrowserWindowInterface::Type type)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      browser_(CHECK_DEREF(browser)),
      tab_strip_model_(CHECK_DEREF(tab_strip_model)),
      session_id_(session_id),
      type_(type) {
  // There should be a window in the browser.
  CHECK(browser->GetWindow());
  tab_strip_model_->AddObserver(this);
}

BrowserSyncedWindowDelegate::~BrowserSyncedWindowDelegate() = default;

void BrowserSyncedWindowDelegate::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (selection.active_tab_changed()) {
    content::WebContents* const old_contents =
        change.type() == TabStripModelChange::kReplaced
            ? change.GetReplace()->old_contents.get()
            : (selection.old_state.active_tab()
                   ? selection.old_state.active_tab()->GetContents()
                   : nullptr);
    content::WebContents* const new_contents =
        selection.new_state.active_tab()
            ? selection.new_state.active_tab()->GetContents()
            : nullptr;
    ResetTabCachedLastActiveTimeForContents(old_contents);
    ResetTabCachedLastActiveTimeForContents(new_contents);
  }
}

bool BrowserSyncedWindowDelegate::IsTabPinned(
    const sync_sessions::SyncedTabDelegate* tab) const {
  for (tabs::TabInterface* tab_interface : *tab_strip_model_) {
    sync_sessions::SyncedTabDelegate* current =
        BrowserSyncedTabDelegate::From(tab_interface);
    if (tab == current) {
      return tab_interface->IsPinned();
    }
  }
  // The window and tab are not always updated atomically, so it's possible
  // one of the values was stale. We'll retry later, just ignore for now.
  return false;
}

sync_sessions::SyncedTabDelegate* BrowserSyncedWindowDelegate::GetTabAt(
    int index) const {
  return BrowserSyncedTabDelegate::From(tab_strip_model_->GetTabAtIndex(index));
}

SessionID BrowserSyncedWindowDelegate::GetTabIdAt(int index) const {
  return GetTabAt(index)->GetSessionId();
}

bool BrowserSyncedWindowDelegate::HasWindow() const {
  return true;
}

SessionID BrowserSyncedWindowDelegate::GetSessionId() const {
  return session_id_;
}

int BrowserSyncedWindowDelegate::GetTabCount() const {
  return tab_strip_model_->count();
}

bool BrowserSyncedWindowDelegate::IsTypeNormal() const {
  return type_ == BrowserWindowInterface::TYPE_NORMAL;
}

bool BrowserSyncedWindowDelegate::IsTypePopup() const {
  return type_ == BrowserWindowInterface::TYPE_POPUP;
}

bool BrowserSyncedWindowDelegate::IsSessionRestoreInProgress() const {
  return false;
}

bool BrowserSyncedWindowDelegate::ShouldSync() const {
  if (!IsTypeNormal() && !IsTypePopup()) {
    return false;
  }

  // Do not sync windows which are about to be closed.
  return !browser_->capabilities()->IsAttemptingToCloseBrowser();
}
