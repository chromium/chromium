// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_desktop_android.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/browser_ui/glic_toast.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/widget/glic_co_browse_views.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {

namespace {

// Returns whether `tab`'s browser window is visible and not in
// Picture-in-Picture (`BaseWindow::IsVisible()` remains true while an Android
// PiP activity is paused).
bool IsTabWindowVisible(const tabs::TabInterface& tab) {
  const BrowserWindowInterface* browser = tab.GetBrowserWindowInterface();
  const ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  return window && IsWindowVisible(window->GetNativeWindow());
}

}  // namespace

GlicSidePanelCoordinatorDesktopAndroid::GlicSidePanelCoordinatorDesktopAndroid(
    tabs::TabInterface* tab_interface,
    SidePanelRegistry* side_panel_registry,
    Profile* profile)
    : GlicSidePanelCoordinator(tab_interface),
      tab_(tab_interface),
      side_panel_registry_(side_panel_registry),
      glic_service_(GlicKeyedServiceFactory::GetGlicKeyedService(profile)) {
  CHECK(side_panel_registry_);
  if (glic_service_) {
    on_glic_enabled_changed_subscription_ =
        glic_service_->enabling().RegisterAllowedChanged(base::BindRepeating(
            &GlicSidePanelCoordinatorDesktopAndroid::OnGlicEnabledChanged,
            base::Unretained(this)));
    if (glic_service_->enabling().IsAllowed()) {
      CreateAndRegisterEntry();
    }
  }
}

GlicSidePanelCoordinatorDesktopAndroid::
    ~GlicSidePanelCoordinatorDesktopAndroid() {
  if (entry_) {
    entry_->RemoveObserver(this);
  }
}

void GlicSidePanelCoordinatorDesktopAndroid::CreateAndRegisterEntry() {
  if (side_panel_registry_->GetEntryForKey(
          SidePanelEntry::Key(SidePanelEntry::Id::kGlic))) {
    return;
  }

  auto entry = std::make_unique<SidePanelEntry>(
      base::FeatureList::IsEnabled(features::kGlicUseToolbarHeightSidePanel)
          ? SidePanelType::kToolbar
          : SidePanelType::kContent,
      SidePanelEntry::Key(SidePanelEntry::Id::kGlic),
      base::BindRepeating(&GlicSidePanelCoordinatorDesktopAndroid::CreateView,
                          base::Unretained(this)),
      base::BindRepeating(
          &GlicSidePanelCoordinatorDesktopAndroid::GetPreferredWidth,
          base::Unretained(this)));
  entry->SetProperty(kSidePanelTitleKey,
                     l10n_util::GetStringUTF16(IDS_GLIC_WINDOW_TITLE));
  entry->set_should_show_header(false);
  entry->set_should_show_ephemerally_in_toolbar(false);
  entry->AddObserver(this);
  entry_ = entry->GetWeakPtr();
  side_panel_registry_->Register(std::move(entry));
}

void GlicSidePanelCoordinatorDesktopAndroid::Show(const ShowOptions& options) {
  auto* window_side_panel_ui = GetWindowSidePanelUI();
  if (!window_side_panel_ui || !entry_) {
    return;
  }
  if (!tab_->IsActivated()) {
    if (entry_) {
      // The tab is in the background, so we just mark it for showing the glic
      // side panel when it becomes the active tab. eg. This flow can be
      // encountered when a background tab is bound via daisy chaining.
      side_panel_registry_->SetActiveEntry(entry_.get());
      SetState(State::kBackgrounded);
    }
    return;
  }
  window_side_panel_ui->Show(entry_->key(), options.open_trigger,
                             options.suppress_animations);
}

void GlicSidePanelCoordinatorDesktopAndroid::Close(
    const CloseOptions& options) {
  if (co_browse_views_) {
    co_browse_views_->OnPanelClosed();
  }
  auto* window_side_panel_ui = GetWindowSidePanelUI();
  if (!window_side_panel_ui || !entry_) {
    return;
  }
  if (state_ == State::kShown) {
    window_side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                                options.suppress_animations);
    return;
  }
  if (state_ == State::kBackgrounded) {
    if (IsGlicSidePanelActive()) {
      side_panel_registry_->ResetActiveEntry();
    }
    SetState(State::kClosed);
  }
}

bool GlicSidePanelCoordinatorDesktopAndroid::IsShowing() const {
  return state_ == State::kShown;
}

GlicSidePanelCoordinator::State
GlicSidePanelCoordinatorDesktopAndroid::state() {
  return state_;
}

bool GlicSidePanelCoordinatorDesktopAndroid::SupportsPeek() const {
  return false;
}

void GlicSidePanelCoordinatorDesktopAndroid::OnEntryHidden(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  CHECK_EQ(entry->key().id(), SidePanelEntry::Id::kGlic);
  if (reason == SidePanelEntryHideReason::kBackgrounded ||
      reason == SidePanelEntryHideReason::kWindowResized) {
    SetState(State::kBackgrounded);
    if (reason == SidePanelEntryHideReason::kWindowResized) {
      MaybeShowResizeToast();
    }
  } else {
    if (co_browse_views_) {
      co_browse_views_->OnPanelClosed();
    }
    SetState(State::kClosed);
  }
}

void GlicSidePanelCoordinatorDesktopAndroid::OnEntryShown(
    SidePanelEntry* entry) {
  CHECK_EQ(entry->key().id(), SidePanelEntry::Id::kGlic);
  resize_toast_.reset();
  SetState(State::kShown);
}

void GlicSidePanelCoordinatorDesktopAndroid::OnEntryShowDeferred(
    SidePanelEntry* entry) {
  CHECK_EQ(entry->key().id(), SidePanelEntry::Id::kGlic);
  SetState(State::kBackgrounded);
  MaybeShowResizeToast();
}

void GlicSidePanelCoordinatorDesktopAndroid::MaybeShowResizeToast() {
  // Avoid showing the same toast in quick succession.
  //
  // For example, if a tab with Glic side panel is moved from a wide window to a
  // narrow window, SidePanelCoordinatorAndroid::Show() will be called twice
  // since both Glic and SidePanelCoordinatorAndroid observe active tab
  // changes.
  //
  // This will cause OnEntryShowDeferred() to be called twice in quick
  // succession, but we shouldn't show the same toast, dismiss it, then show
  // it again.
  //
  // SidePanelCoordinatorAndroid::Show() can't handle this by only triggering
  // OnEntryShowDeferred() once per SidePanelEntry, because we do have cases
  // where OnEntryShowDeferred() should be triggered multiple times, such as
  // moving a Glic tab between multiple narrow windows.
  //
  // Another case is when the user repeatedly attempts to open Glic with a
  // keyboard shortcut, but the window is too small.
  if (resize_toast_ && resize_toast_->IsShowing()) {
    return;
  }

  if (!tab_ || !glic_service_) {
    return;
  }

  // Entering Picture-in-Picture or backgrounding shrinks the window without a
  // user-initiated narrow resize; keep tasks running and skip the toast.
  if (!IsTabWindowVisible(*tab_)) {
    return;
  }

  bool is_actuating = false;
  if (auto* instance =
          glic_service_->instance_coordinator().GetInstanceForTab(tab_)) {
    is_actuating = instance->IsActuating();
    if (auto* task_manager = instance->GetActorTaskManager()) {
      task_manager->PauseTask();
    }
  }

  int title_res_id =
      is_actuating ? IDS_GLIC_TASK_PAUSED_TITLE : IDS_GLIC_CHAT_HIDDEN_TITLE;
  int description_res_id = is_actuating ? IDS_GLIC_TASK_PAUSED_DESCRIPTION
                                        : IDS_GLIC_CHAT_HIDDEN_DESCRIPTION;

  resize_toast_ = GlicToast::Show(*tab_, title_res_id, description_res_id);
}

void GlicSidePanelCoordinatorDesktopAndroid::OnGlicEnabledChanged() {
  // Maybe register side panel entry if not yet registered.
  if (glic_service_ && glic_service_->enabling().IsAllowed()) {
    CreateAndRegisterEntry();
  }
}

void GlicSidePanelCoordinatorDesktopAndroid::SetCoBrowseViews(
    std::unique_ptr<GlicCoBrowseViews> co_browse_views) {
  if (!co_browse_views_ && !co_browse_views) {
    return;
  }
  co_browse_views_ = std::move(co_browse_views);
  if (entry_) {
    entry_->ClearCachedView();
  }
}

GlicCoBrowseViews* GlicSidePanelCoordinatorDesktopAndroid::GetCoBrowseViews()
    const {
  return co_browse_views_.get();
}

SidePanelNativeView GlicSidePanelCoordinatorDesktopAndroid::CreateView(
    SidePanelEntryScope& scope) {
  if (!co_browse_views_) {
    return nullptr;
  }
  // `GetOrCreateJavaCoBrowseViews()` returns an untyped `jobject` until
  // `chrome/browser/glic/` is migrated.
  auto java_views =
      co_browse_views_->GetOrCreateJavaCoBrowseViews().As<JCoBrowseViews>();
  if (!java_views) {
    return nullptr;
  }
  auto view = context_sharing::CoBrowseViewsBridge::GetViewFromCoBrowseViews(
      java_views);
  if (!view) {
    return nullptr;
  }
  return std::make_unique<SidePanelNativeViewAndroid>(
      view, context_sharing::CoBrowseViewsBridge::
                GetSidePanelBackPressDelegateFromCoBrowseViews(java_views));
}

base::CallbackListSubscription
GlicSidePanelCoordinatorDesktopAndroid::AddStateCallback(
    base::RepeatingCallback<void(State state)> callback) {
  return state_changed_callbacks_.Add(std::move(callback));
}

int GlicSidePanelCoordinatorDesktopAndroid::GetPreferredWidth() {
  return features::kGlicSidePanelMinWidth.Get();
}

bool GlicSidePanelCoordinatorDesktopAndroid::IsGlicSidePanelActive() {
  if (!side_panel_registry_) {
    return false;
  }
  auto* glic_side_panel_entry = side_panel_registry_->GetEntryForKey(
      SidePanelEntryKey(SidePanelEntry::Id::kGlic));
  if (!glic_side_panel_entry) {
    return false;
  }
  const auto& active_entry = side_panel_registry_->GetActiveEntry();
  if (!active_entry.has_value() ||
      active_entry.value() != glic_side_panel_entry) {
    return false;
  }
  return true;
}

SidePanelUI* GlicSidePanelCoordinatorDesktopAndroid::GetWindowSidePanelUI()
    const {
  if (auto* window = tab_->GetBrowserWindowInterface()) {
    return SidePanelUI::From(window);
  }
  return nullptr;
}

void GlicSidePanelCoordinatorDesktopAndroid::SetState(State new_state) {
  state_ = new_state;
  state_changed_callbacks_.Notify(state_);
}

}  // namespace glic
