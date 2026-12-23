// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_android.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/tab_bottom_sheet_bridge.h"
#include "chrome/browser/glic/widget/glic_co_browse_views.h"
#include "chrome/browser/profiles/profile.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"

namespace glic {

GlicSidePanelCoordinatorAndroid::GlicSidePanelCoordinatorAndroid(
    tabs::TabInterface* tab)
    : GlicSidePanelCoordinator(tab), tab_(*tab) {
  did_activate_subscription_ = tab_->RegisterDidActivate(
      base::BindRepeating(&GlicSidePanelCoordinatorAndroid::OnTabDidActivate,
                          base::Unretained(this)));
  will_deactivate_subscription_ = tab_->RegisterWillDeactivate(
      base::BindRepeating(&GlicSidePanelCoordinatorAndroid::OnTabWillDeactivate,
                          base::Unretained(this)));
  will_detach_subscription_ = tab_->RegisterWillDetach(
      base::BindRepeating(&GlicSidePanelCoordinatorAndroid::OnTabWillDetach,
                          base::Unretained(this)));

  manager_initialized_subscription_ =
      context_sharing::TabBottomSheetBridge::RegisterManagerInitializedCallback(
          base::BindRepeating(
              &GlicSidePanelCoordinatorAndroid::OnManagerInitialized,
              base::Unretained(this)));
}

GlicSidePanelCoordinatorAndroid::~GlicSidePanelCoordinatorAndroid() = default;

void GlicSidePanelCoordinatorAndroid::SetCoBrowseViews(
    std::unique_ptr<GlicCoBrowseViews> co_browse_views) {
  co_browse_views_ = std::move(co_browse_views);
}

GlicCoBrowseViews* GlicSidePanelCoordinatorAndroid::GetCoBrowseViews() const {
  return co_browse_views_.get();
}

void GlicSidePanelCoordinatorAndroid::Show(const ShowOptions& options) {
  if ((options.initial_state == ShowOptions::InitialState::kExpanded &&
       state_ == State::kShown) ||
      (options.initial_state == ShowOptions::InitialState::kPeeked &&
       state_ == State::kPeek)) {
    return;
  }

  if (!tab_->IsActivated()) {
    SetState(State::kBackgrounded);
    return;
  }

  EnsureBottomSheetBridgeCreated();

  // If the Java bottom sheet manager layout infrastructure is not ready yet
  // (e.g. during startup or activity recreation before layout inflation
  // completes), defer showing Glic until OnManagerInitialized.
  if (!tab_bottom_sheet_bridge_->IsManagerReady()) {
    bool keep_expanded = pending_show_options_.has_value() &&
                         pending_show_options_->initial_state ==
                             ShowOptions::InitialState::kExpanded;
    pending_show_options_ = options;
    if (keep_expanded) {
      pending_show_options_->initial_state =
          ShowOptions::InitialState::kExpanded;
    }
    return;
  }

  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> java_views;
  if (co_browse_views_) {
    // `GetOrCreateJavaCoBrowseViews()` returns an untyped `jobject` until
    // `chrome/browser/glic/` is migrated.
    java_views =
        co_browse_views_->GetOrCreateJavaCoBrowseViews().As<JCoBrowseViews>();
  }
  bool shown = tab_bottom_sheet_bridge_->Show(
      java_views,
      /*animate=*/!options.suppress_animations,
      /*starts_expanded=*/options.initial_state ==
          ShowOptions::InitialState::kExpanded);
  if (shown) {
    if (options.initial_state == ShowOptions::InitialState::kExpanded) {
      SetState(State::kShown);
    } else {
      SetState(State::kPeek);
    }
  } else {
    // If the sheet failed to show (e.g. due to being suppressed by a
    // TokenHolder, or placed in a queue behind a higher priority sheet), the
    // Java layer will NOT fire the onBottomSheetClosed callback. We must
    // immediately transition to closed and notify observers even if `state_`
    // was already `kClosed`, so we don't leave an active embedder and deadlock
    // future Close() calls.
    if (co_browse_views_) {
      co_browse_views_->OnPanelClosed();
    }
    SetState(State::kClosed, /*force_notify=*/true);
  }
  pending_show_options_.reset();
  restore_expanded_on_recreation_ = false;
}

void GlicSidePanelCoordinatorAndroid::Close(const CloseOptions& options) {
  pending_show_options_.reset();
  restore_expanded_on_recreation_ = false;
  if (co_browse_views_) {
    co_browse_views_->OnPanelClosed();
  }
  if (state_ == State::kClosed) {
    return;
  }

  if (state_ == State::kBackgrounded) {
    SetState(State::kClosed);
    return;
  }

  CHECK(tab_bottom_sheet_bridge_);
  tab_bottom_sheet_bridge_->Close(/*animate=*/!options.suppress_animations);
}

void GlicSidePanelCoordinatorAndroid::SuppressBottomSheetForTesting(
    bool suppress) {
  EnsureBottomSheetBridgeCreated();
  tab_bottom_sheet_bridge_->SuppressBottomSheetForTesting(suppress);  // IN-TEST
}

bool GlicSidePanelCoordinatorAndroid::GetRestoreExpandedOnRecreationForTesting()
    const {
  return restore_expanded_on_recreation_;
}

bool GlicSidePanelCoordinatorAndroid::HasBottomSheetBridgeForTesting() const {
  return tab_bottom_sheet_bridge_ != nullptr;
}

bool GlicSidePanelCoordinatorAndroid::IsShowing() const {
  return state_ == State::kShown;
}

GlicSidePanelCoordinator::State GlicSidePanelCoordinatorAndroid::state() {
  return state_;
}

bool GlicSidePanelCoordinatorAndroid::SupportsPeek() const {
  return true;
}

base::CallbackListSubscription
GlicSidePanelCoordinatorAndroid::AddStateCallback(
    base::RepeatingCallback<void(State state)> callback) {
  return state_callbacks_.Add(std::move(callback));
}

int GlicSidePanelCoordinatorAndroid::GetPreferredWidth() {
  return 0;
}

bool GlicSidePanelCoordinatorAndroid::IsGlicSidePanelActive() {
  return state_ != State::kClosed;
}

void GlicSidePanelCoordinatorAndroid::OnClosed() {
  pending_show_options_.reset();
  if (state_ == State::kBackgrounded) {
    return;
  }
  if (co_browse_views_) {
    co_browse_views_->OnPanelClosed();
  }
  restore_expanded_on_recreation_ = false;
  SetState(State::kClosed);
}

void GlicSidePanelCoordinatorAndroid::OnSuppressed() {}

void GlicSidePanelCoordinatorAndroid::OnOpened(bool is_expanded) {
  SetState(is_expanded ? State::kShown : State::kPeek);
}

void GlicSidePanelCoordinatorAndroid::OnManagerInitialized(
    ui::WindowAndroid* window) {
  if (!pending_show_options_.has_value()) {
    return;
  }

  // Verify that the window being initialized corresponds to the WindowAndroid
  // hosting this tab.
  content::WebContents* web_contents = tab_->GetContents();
  ui::WindowAndroid* tab_window =
      web_contents ? web_contents->GetTopLevelNativeWindow() : nullptr;

  if (tab_window == window) {
    EnsureBottomSheetBridgeCreated();
    if (co_browse_views_) {
      co_browse_views_->RecreateJavaCoBrowseViews();
    }
    ShowOptions options = std::exchange(pending_show_options_, std::nullopt)
                              .value_or(ShowOptions());
    if (std::exchange(restore_expanded_on_recreation_, false)) {
      options.initial_state = ShowOptions::InitialState::kExpanded;
    }
    Show(options);
  }
}

void GlicSidePanelCoordinatorAndroid::EnsureBottomSheetBridgeCreated() {
  if (!tab_bottom_sheet_bridge_) {
    tab_bottom_sheet_bridge_ =
        std::make_unique<context_sharing::TabBottomSheetBridge>(this, &*tab_);
  }
}

void GlicSidePanelCoordinatorAndroid::SetState(State state, bool force_notify) {
  if (state_ == state && !force_notify) {
    return;
  }
  state_ = state;
  state_callbacks_.Notify(state_);
}

void GlicSidePanelCoordinatorAndroid::SaveStateBeforeDeactivation() {
  if (state_ == State::kBackgrounded) {
    return;
  }
  restore_expanded_on_recreation_ = state_ == State::kShown;
}

void GlicSidePanelCoordinatorAndroid::OnTabDidActivate(
    tabs::TabInterface* tab) {
  if (state_ == State::kClosed) {
    return;
  }

  ShowOptions options;
  options.suppress_animations = true;
  options.initial_state = ShowOptions::InitialState::kPeeked;
  Show(options);
}

void GlicSidePanelCoordinatorAndroid::OnTabWillDeactivate(
    tabs::TabInterface* tab) {
  pending_show_options_.reset();
  if (state_ == State::kClosed) {
    return;
  }

  SaveStateBeforeDeactivation();
  SetState(State::kBackgrounded);

  if (tab_bottom_sheet_bridge_) {
    tab_bottom_sheet_bridge_->Close(/*animate=*/false);
  }
}

void GlicSidePanelCoordinatorAndroid::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason detach_reason) {
  // Set the state to backgrounded and close the bottom sheet bridge when
  // detaching, so that Glic is correctly deactivated. This handles cases where
  // the tab is being deleted, or moved to another window (such as during a
  // foldable fold/unfold).
  pending_show_options_.reset();
  if (state_ != State::kClosed) {
    SaveStateBeforeDeactivation();
    SetState(State::kBackgrounded);
    if (tab_bottom_sheet_bridge_) {
      tab_bottom_sheet_bridge_->Close(/*animate=*/false);
    }
  }
}

}  // namespace glic
