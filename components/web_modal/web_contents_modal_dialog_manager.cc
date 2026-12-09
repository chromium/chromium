// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_modal/web_contents_modal_dialog_manager.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "components/back_forward_cache/back_forward_cache_disable.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"

using content::WebContents;

namespace web_modal {

WebContentsModalDialogManager::~WebContentsModalDialogManager() {
  DCHECK(child_dialogs_.empty());
}

void WebContentsModalDialogManager::SetDelegate(
    WebContentsModalDialogManagerDelegate* d) {
  // If the delegate hasn't changed, return early avoid redundant
  // synchronization.
  if (delegate_ == d) {
    return;
  }
  delegate_ = d;
  // Synchronize the web contents blocked state with the new delegate when a
  // dialog is active. This ensures the new window's TabModel correctly reflects
  // an active dialog after a tab is moved between windows, while avoiding
  // redundant focus changes when there are no dialogs.
  delegate_needs_block_sync_ = (delegate_ != nullptr);
  UpdateDialogHost();
}

// TODO(gbillock): Maybe "ShowBubbleWithManager"?
void WebContentsModalDialogManager::ShowDialogWithManager(
    gfx::NativeWindow dialog,
    std::unique_ptr<SingleWebContentsDialogManager> manager) {
  base::WeakPtr<WebContentsModalDialogManager> weak_this =
      weak_factory_.GetWeakPtr();
  observer_list_.Notify(&Observer::OnWillShow);
  if (!weak_this) {
    return;
  }

  const bool was_empty = child_dialogs_.empty();
  child_dialogs_.emplace_back(dialog, std::move(manager),
                              /*needs_host_update=*/delegate_ != nullptr);
  if (was_empty && !closing_all_dialogs_ && delegate_ &&
      delegate_->IsWebContentsVisible(web_contents())) {
    pending_visibility_action_ = PendingVisibilityAction::kShow;
  }

  Reconcile();
}

bool WebContentsModalDialogManager::IsDialogActive() const {
  return !child_dialogs_.empty();
}

void WebContentsModalDialogManager::FocusTopmostDialog() const {
  DCHECK(!child_dialogs_.empty());
  child_dialogs_.front().manager->Focus();
}

void WebContentsModalDialogManager::UpdateDialogHost() {
  if (child_dialogs_.empty()) {
    return;
  }
  for (DialogState& dialog : child_dialogs_) {
    dialog.needs_host_update = true;
  }
  Reconcile();
}

void WebContentsModalDialogManager::AddObserver(Observer* observer) {
  observer_list_.AddObserver(observer);
}

void WebContentsModalDialogManager::RemoveObserver(Observer* observer) {
  observer_list_.RemoveObserver(observer);
}

content::WebContents* WebContentsModalDialogManager::GetWebContents() const {
  return web_contents();
}

void WebContentsModalDialogManager::WillClose(gfx::NativeWindow dialog) {
  auto dlg = std::ranges::find(child_dialogs_, dialog, &DialogState::dialog);

  // The Views tab contents modal dialog calls WillClose twice.  Ignore the
  // second invocation.
  if (dlg == child_dialogs_.end()) {
    return;
  }

  const bool removed_topmost_dialog = dlg == child_dialogs_.begin();
  child_dialogs_.erase(dlg);
  if (child_dialogs_.empty()) {
    pending_visibility_action_ = PendingVisibilityAction::kNone;
  } else if (removed_topmost_dialog) {
    pending_visibility_action_ =
        (!closing_all_dialogs_ && delegate_ &&
         delegate_->IsWebContentsVisible(web_contents()))
            ? PendingVisibilityAction::kShow
            : PendingVisibilityAction::kNone;
  }

  Reconcile();
}

WebContentsModalDialogManager::WebContentsModalDialogManager(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<WebContentsModalDialogManager>(
          *web_contents),
      web_contents_visibility_(web_contents->GetVisibility()) {}

WebContentsModalDialogManager::DialogState::DialogState(
    gfx::NativeWindow dialog,
    std::unique_ptr<SingleWebContentsDialogManager> mgr,
    bool needs_host_update)
    : dialog(dialog),
      manager(std::move(mgr)),
      needs_host_update(needs_host_update) {}

WebContentsModalDialogManager::DialogState::DialogState(DialogState&& state) =
    default;

WebContentsModalDialogManager::DialogState::~DialogState() = default;

// TODO(gbillock): Move this to Views impl within Show()? It would
// call WebContents* contents = native_delegate_->GetWebContents(); and
// then set the block state. Advantage: could restrict some of the
// WCMDM delegate methods, then, and pass them behind the scenes.
void WebContentsModalDialogManager::BlockWebContentsInteraction(bool blocked) {
  WebContents* contents = web_contents();
  if (!contents) {
    // The WebContents has already disconnected.
    return;
  }

  if (blocked) {
    if (!scoped_ignore_input_events_) {
      scoped_ignore_input_events_ = contents->IgnoreInputEvents(std::nullopt);
    }
  } else {
    scoped_ignore_input_events_.reset();
  }
  if (delegate_) {
    delegate_->SetWebContentsBlocked(contents, blocked);
  }
}

void WebContentsModalDialogManager::Reconcile() {
  if (is_reconciling_ || closing_all_dialogs_) {
    return;
  }

  base::WeakPtr<WebContentsModalDialogManager> weak_this =
      weak_factory_.GetWeakPtr();
  is_reconciling_ = true;

  while (weak_this) {
    // 1. Propagate the current host to any dialog needing a host update.
    auto stale_host_it = std::ranges::find(child_dialogs_, true,
                                           &DialogState::needs_host_update);
    if (stale_host_it != child_dialogs_.end()) {
      stale_host_it->needs_host_update = false;
      // Delegate can be null on Views/Win32 during tab drag.
      stale_host_it->manager->HostChanged(
          delegate_ ? delegate_->GetWebContentsModalDialogHost(web_contents())
                    : nullptr);
      continue;
    }

    // 2. Synchronize WebContents input blocking and delegate blocked state.
    const bool should_block = !child_dialogs_.empty();
    if (should_block != is_web_contents_blocked_ ||
        (should_block && delegate_ && delegate_needs_block_sync_)) {
      is_web_contents_blocked_ = should_block;
      delegate_needs_block_sync_ = false;
      BlockWebContentsInteraction(should_block);
      continue;
    }

    // 3. Apply any pending visibility change to the front dialog.
    if (pending_visibility_action_ != PendingVisibilityAction::kNone) {
      const PendingVisibilityAction action = std::exchange(
          pending_visibility_action_, PendingVisibilityAction::kNone);
      if (!child_dialogs_.empty()) {
        if (action == PendingVisibilityAction::kHide) {
          child_dialogs_.front().manager->Hide();
          continue;
        }
        if (delegate_) {
          child_dialogs_.front().manager->Show();
          continue;
        }
      }
    }

    break;
  }

  if (weak_this) {
    is_reconciling_ = false;
  }
}

void WebContentsModalDialogManager::CloseAllDialogs() {
  const bool was_closing = closing_all_dialogs_;
  closing_all_dialogs_ = true;
  pending_visibility_action_ = PendingVisibilityAction::kNone;

  base::WeakPtr<WebContentsModalDialogManager> weak_this =
      weak_factory_.GetWeakPtr();
  // Clear out any dialogs since we are leaving this page entirely.
  while (weak_this) {
    if (!child_dialogs_.empty()) {
      child_dialogs_.front().manager->Close();
      continue;
    }
    if (is_web_contents_blocked_) {
      is_web_contents_blocked_ = false;
      delegate_needs_block_sync_ = false;
      BlockWebContentsInteraction(false);
      continue;
    }
    break;
  }
  if (!weak_this) {
    return;
  }

  closing_all_dialogs_ = was_closing;
}

void WebContentsModalDialogManager::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }

  if (!child_dialogs_.empty()) {
    // Disable BFCache for the page which had any modal dialog open.
    // This prevents the page which has print, confirm form resubmission, http
    // password dialogs, etc. to go in to BFCache. We can't simply dismiss the
    // dialogs in the case, since they are requesting meaningful input from the
    // user that affects the loading or display of the content.
    content::BackForwardCache::DisableForRenderFrameHost(
        navigation_handle->GetPreviousRenderFrameHostId(),
        back_forward_cache::DisabledReason(
            back_forward_cache::DisabledReasonId::kModalDialog));
  }

  // Close constrained windows if necessary.
  if (!net::registry_controlled_domains::SameDomainOrHost(
          navigation_handle->GetPreviousPrimaryMainFrameURL(),
          navigation_handle->GetURL(),
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    observer_list_.Notify(&Observer::OnWillCloseOnNavigation);
    CloseAllDialogs();
  }
}

void WebContentsModalDialogManager::DidGetIgnoredUIEvent() {
  if (!child_dialogs_.empty()) {
    child_dialogs_.front().manager->Focus();
  }
}

void WebContentsModalDialogManager::OnVisibilityChanged(
    content::Visibility visibility) {
  const content::Visibility previous_web_contents_visibility =
      web_contents_visibility_;
  web_contents_visibility_ = visibility;
  if (child_dialogs_.empty()) {
    return;
  }

  // Hide the dialog if the web contents are newly hidden.
  if (previous_web_contents_visibility != content::Visibility::HIDDEN &&
      web_contents_visibility_ == content::Visibility::HIDDEN) {
    pending_visibility_action_ = PendingVisibilityAction::kHide;
    Reconcile();
    return;
  }

  // Show the dialog if it transitioned from HIDDEN to VISIBLE or OCCLUDED.
  if ((previous_web_contents_visibility == content::Visibility::HIDDEN &&
       web_contents_visibility_ != content::Visibility::HIDDEN) ||
      // Or from OCCLUDED to VISIBLE if the dialog is no longer active.
      (previous_web_contents_visibility == content::Visibility::OCCLUDED &&
       web_contents_visibility_ == content::Visibility::VISIBLE &&
       !child_dialogs_.front().manager->IsActive())) {
    // TODO(crbug.com/40283251): Add an interaction test for this.
    pending_visibility_action_ = PendingVisibilityAction::kShow;
    Reconcile();
  }
}

void WebContentsModalDialogManager::WebContentsDestroyed() {
  // First cleanly close all child dialogs.
  // TODO(mpcomplete): handle case if MaybeCloseChildWindows() already asked
  // some of these to close.  CloseAllDialogs is async, so it might get called
  // twice before it runs.
  CloseAllDialogs();
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(WebContentsModalDialogManager);

}  // namespace web_modal
