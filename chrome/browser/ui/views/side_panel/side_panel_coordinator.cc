// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_waiter.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_metrics.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_ui_base.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_header.h"
#include "chrome/browser/ui/views/side_panel/side_panel_header_controller.h"
#include "chrome/browser/ui/views/side_panel/side_panel_toolbar_pinning_controller.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

namespace {

bool IsSidePanelWidgetActive(const SidePanel* side_panel) {
  const views::Widget* widget = side_panel ? side_panel->GetWidget() : nullptr;
  return widget && widget->IsActive();
}

bool ShouldFocusOnShow(bool focus_on_show,
                       std::optional<SidePanelOpenTrigger> open_trigger) {
  return focus_on_show && open_trigger != SidePanelOpenTrigger::kTabChanged;
}

}  // namespace

SidePanelCoordinator::SidePanelCoordinator(BrowserWindowInterface* browser)
    : SidePanelUIBase(browser),
      browser_(CHECK_DEREF(browser)),
      side_panel_toolbar_pinning_controller_(
          std::make_unique<SidePanelToolbarPinningController>(browser)),
      zoom_helper_(CHECK_DEREF(browser)) {
  // SidePanelCoordinator should only be created for the Views implementation of
  // the BrowserWindow.
  SidePanel* side_panel = GetSidePanel();
  CHECK(side_panel);

  // TODO(pbos): Investigate whether the side panels should be creatable when
  // the ToolbarView does not create a button for them. This specifically seems
  // to hit web apps. See https://crbug.com/40803038.
  side_panel_observation_.Observe(side_panel);
}

SidePanelCoordinator::~SidePanelCoordinator() = default;

void SidePanelCoordinator::TearDownPreBrowserWindowDestruction() {
  Close(SidePanelEntryHideReason::kSidePanelClosed,
        /*suppress_animations=*/true);
  side_panel_toolbar_pinning_controller_.reset();
}

void SidePanelCoordinator::OverrideContentsWidth(int width) {
  GetSidePanel()->OverrideContentsWidth(width);
}

void SidePanelCoordinator::ResetContentsWidthOverride() {
  GetSidePanel()->ResetContentsWidthOverride();
}

void SidePanelCoordinator::Toggle(SidePanelEntryKey key,
                                  SidePanelOpenTrigger open_trigger) {
  // If an entry is already showing in the sidepanel, the sidepanel
  // should be closed.
  SidePanel* side_panel = GetSidePanel();
  SidePanelEntry* const entry = GetEntryForKey(key);
  if (entry && IsSidePanelEntryShowing(key) && !side_panel->IsClosing()) {
    Close();
    return;
  }

  // If the entry is the loading entry and is toggled,
  // it should also be closed. This handles quick double clicks
  // to close the sidepanel.
  if (entry && IsSidePanelShowing() && waiter()->loading_entry() == entry) {
    waiter()->ResetLoadingEntryIfNecessary();
    Close();
    return;
  }

  std::optional<UniqueKey> unique_key = GetUniqueKeyForKey(key);
  if (unique_key.has_value()) {
    Show(unique_key.value(), open_trigger, DisplayOptions{});
  }
}

void SidePanelCoordinator::ShowFrom(
    SidePanelEntryKey entry_key,
    gfx::Rect starting_bounds_in_browser_coordinates) {
  SidePanel* side_panel = GetSidePanel();
  side_panel->set_animation_starting_bounds_for_content(
      starting_bounds_in_browser_coordinates);
  SidePanelUI::Show(entry_key);
}

content::WebContents* SidePanelCoordinator::GetFocusedZoomableContents() {
  // The entry keeps showing until the close animation ends, but the zoom
  // commands should not target a side panel that is going away, even if focus
  // moves back into it.
  SidePanel* const side_panel =
      views::AsViewClass<SidePanel>(side_panel_observation_.GetSource());
  if (!side_panel || side_panel->IsClosing()) {
    return nullptr;
  }
  return zoom_helper_.GetFocusedZoomableContents();
}

content::WebContents* SidePanelCoordinator::GetWebContentsForTest(
    SidePanelEntryId id) {
  if (auto* entry = GetEntryForKey(SidePanelEntryKey(id))) {
    entry->CacheView(entry->GetContent());
    if (entry->CachedView()) {
      if (auto* view = entry->CachedView()->GetViewByID(
              SidePanelWebUIView::kSidePanelWebViewId)) {
        return (static_cast<views::WebView*>(view))->web_contents();
      }
    }
  }
  return nullptr;
}

void SidePanelCoordinator::DisableAnimationsForTesting() {
  GetSidePanel()->DisableAnimationsForTesting();  // IN-TEST
}

void SidePanelCoordinator::Show(
    UniqueKey input,
    std::optional<SidePanelOpenTrigger> open_trigger,
    const DisplayOptions& options) {
  AssertReentrancyAllowed();
  // Side panel is not supported for non-normal browsers.
  if (browser_->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return;
  }

  SidePanelEntry* entry = GetEntryForUniqueKey(input);
  if (!entry) {
    return;
  }

  if (!IsSidePanelShowing()) {
    SetOpenedTimestamp(base::TimeTicks::Now());
    SidePanelMetrics::RecordSidePanelOpen(open_trigger);

    // Record usage for side panel promo.
    BrowserUserEducationInterface::From(&*browser_)
        ->NotifyAdditionalConditionEvent("side_panel_shown");

    // Close IPH for side panel if shown.
    ClosePromoAndMaybeNotifyUsed(
        feature_engagement::kIPHReadingListInSidePanelFeature,
        SidePanelEntryId::kReadingList, input.key.id());
    ClosePromoAndMaybeNotifyUsed(
        feature_engagement::kIPHPowerBookmarksSidePanelFeature,
        SidePanelEntryId::kBookmarks, input.key.id());
  }

  SidePanelMetrics::RecordSidePanelShowOrChangeEntryTrigger(open_trigger);

  // If the side panel is already showing, cancel all loads and do nothing.
  if (IsSidePanelShowing() && *current_key() == input) {
    waiter()->ResetLoadingEntryIfNecessary();

    SidePanel* side_panel = GetSidePanel();
    CHECK(side_panel);
    // If the side panel is in the process of closing, show it instead.
    if (side_panel->state() == SidePanel::State::kClosing) {
      views::View* content_wrapper = side_panel->GetContentParentView();
      // Track the content view before `Open()`, because `ShowFrom()` reparents
      // it into `SidePanelAnimationContentView` during the transition.
      views::ViewTracker content_tracker(
          content_wrapper && !content_wrapper->children().empty()
              ? content_wrapper->children().front()
              : nullptr);
      pending_hide_reason_.reset();
      side_panel->Open(/*animated=*/!options.suppress_animations);
      // The zoom commands can target the side panel again.
      zoom_helper_.UpdateZoomCommands();
      side_panel_toolbar_pinning_controller_->UpdateActiveState(
          entry->key(),
          side_panel_toolbar_pinning_controller_->ShouldShowActiveInToolbar(
              entry));
      entry->OnEntryHideCancelled();
      if (ShouldFocusOnShow(options.focus_on_show, open_trigger) &&
          IsSidePanelShowing() && *current_key() == input &&
          !side_panel->IsClosing() && content_tracker.view()) {
        content_tracker.view()->RequestFocus();
      }
    }
    return;
  }

  SidePanelMetrics::RecordEntryShowTriggeredMetrics(entry->key().id(),
                                                    open_trigger);

  waiter()->WaitForEntry(
      entry,
      base::BindOnce(&SidePanelCoordinator::PopulateSidePanel,
                     base::Unretained(this), options, input, open_trigger));
}

// There are 3 different contexts in which the side panel can be closed. All go
// through Close(). These are:
//   (1) Some C++ code called Close(). This includes built-in features such as
//   LensOverlayController, extensions, and the user clicking the "X" button on
//   the side-panel header. This includes indirect code paths such as Toggle(),
//   and the active side-panel entry being deregistered. This is expected to
//   start the process of closing the side-panel. All tab and window-scoped
//   state is valid.
//   (2) This class was showing a tab-scoped side panel entry. That tab has
//   already been detached (e.g. closed). This class has been informed via
//   TabStripModel::OnTabStripModelChanged. The browser window is still valid
//   but all tab-scoped state is invalid.
//   (3) This class was showing a tab-scoped side panel entry. The window is in
//   the process of closing. All tabs have been detached, and this class was
//   informed via TabStripModel::OnTabStripModelChanged. Both window and
//   tab-scoped state is invalid.
//   (4) At the moment that this comment was written, if this class is showing
//   a window-scoped side-panel entry, and the window is closed via any
//   mechanism, this method is not called.
void SidePanelCoordinator::Close(SidePanelEntryHideReason reason,
                                 bool suppress_animations) {
  CloseInternal(reason, suppress_animations, /*notify_will_hide=*/true,
                /*restore_focus_to_contents=*/std::nullopt);
}

void SidePanelCoordinator::CloseInternal(
    SidePanelEntryHideReason reason,
    bool suppress_animations,
    bool notify_will_hide,
    std::optional<bool> restore_focus_to_contents) {
  AssertReentrancyAllowed();
  SidePanel* const side_panel = GetSidePanel();
  if (!IsSidePanelShowing()) {
    return;
  }

  // Cancel any pending replacement load so it cannot reopen the panel during a
  // close animation or stay stuck after cached views are cleared.
  waiter()->ResetLoadingEntryIfNecessary();

  if (!suppress_animations && side_panel->IsClosing()) {
    return;
  }

  // If we are currently animating the side panel contents so it is parented to
  // the BrowserView, reparent it now so that the entry will be notified it is
  // hidden and `Contains()` sees focus retained across the reparent.
  side_panel->ResetSidePanelAnimationContent();

  bool should_restore_focus = restore_focus_to_contents.value_or(false);
  if (!restore_focus_to_contents.has_value()) {
    views::FocusManager* focus_manager = side_panel->GetFocusManager();
    should_restore_focus =
        IsSidePanelWidgetActive(side_panel) && focus_manager &&
        side_panel->Contains(focus_manager->GetStoredFocusView());
  }

  const UniqueKey closing_key = *current_key();
  auto* toolbar_button_provider = ToolbarButtonProvider::From(&*browser_);
  if (toolbar_button_provider &&
      toolbar_button_provider->GetPinnedToolbarActions()) {
    side_panel_toolbar_pinning_controller_->UpdateActiveState(closing_key.key,
                                                              false);
  }
  pending_hide_reason_ = reason;
  if (notify_will_hide) {
    if (SidePanelEntry* entry = GetEntryForUniqueKey(closing_key)) {
      NotifyEntryWillHide(side_panel, entry, reason);
    }
  }

  side_panel->Close(!suppress_animations);
  if (side_panel->IsClosing()) {
    // The zoom commands stop targeting the side panel while it is closing.
    zoom_helper_.UpdateZoomCommands();
  }

  if (should_restore_focus && IsSidePanelWidgetActive(side_panel) &&
      (!IsSidePanelShowing() || side_panel->IsClosing())) {
    tabs::TabInterface* active_tab = browser_->GetActiveTabInterface();
    if (active_tab && active_tab->GetContents()) {
      active_tab->GetContents()->Focus();
    }
  }
}

SidePanelEntry* SidePanelCoordinator::GetEntryForKey(
    const SidePanelEntry::Key& entry_key) const {
  if (auto* contextual_entry = GetActiveContextualEntryForKey(entry_key)) {
    return contextual_entry;
  }

  return SidePanelRegistry::From(browser())->GetEntryForKey(entry_key);
}

base::WeakPtr<SidePanelEntry> SidePanelCoordinator::GetCurrentEntry() const {
  if (!IsSidePanelShowing()) {
    return nullptr;
  }
  SidePanelEntry* entry = GetEntryForUniqueKey(*current_key());
  return entry ? entry->GetWeakPtr() : nullptr;
}

void SidePanelCoordinator::PopulateSidePanel(
    const DisplayOptions& options,
    const UniqueKey& unique_key,
    std::optional<SidePanelOpenTrigger> open_trigger,
    SidePanelEntry* entry,
    std::optional<SidePanelNativeView> content_view) {
  AssertReentrancyAllowed();
  SidePanel* side_panel = GetSidePanel();
  CHECK(side_panel);

  auto* content_wrapper = side_panel->GetContentParentView();
  CHECK(content_wrapper, base::NotFatalUntil::M162);
  // |content_wrapper| should have either no child views or one child view for
  // the currently hosted SidePanelEntry.
  CHECK(content_wrapper->children().size() <= 1, base::NotFatalUntil::M162);

  // If we are currently animating the side panel contents so it is parented to
  // the BrowserView, reparent it now so that the entry will be notified it is
  // hidden.
  side_panel->ResetSidePanelAnimationContent();

  pending_hide_reason_.reset();
  const SidePanelEntryHideReason hide_reason =
      open_trigger == SidePanelOpenTrigger::kTabChanged
          ? SidePanelEntryHideReason::kBackgrounded
          : SidePanelEntryHideReason::kReplaced;
  base::WeakPtr<SidePanelEntry> previous_entry = GetCurrentEntry();
  bool notified_will_hide = false;
  bool restore_focus_to_contents = false;
  if (!content_wrapper->children().empty()) {
    if (previous_entry) {
      restore_focus_to_contents =
          NotifyEntryWillHide(side_panel, previous_entry.get(), hide_reason);
      notified_will_hide = true;
      auto previous_entry_view = DetachContentView(content_wrapper);
      if (previous_entry) {
        previous_entry->CacheView(std::move(previous_entry_view));
      }
    } else {
      // It is possible for |previous_entry| to no longer exist but for the
      // child view to still be hosted if the tab is removed from the tab strip
      // and the side panel remains open because the next active tab has an
      // active side panel entry. Make sure the remove the child view here.
      DetachContentView(content_wrapper);
    }
  }

  // Re-lookup the incoming entry because OnEntryWillHide() or view detachment
  // above may have deregistered it.
  entry = GetEntryForUniqueKey(unique_key);
  if (!entry) {
    CloseInternal(
        notified_will_hide ? hide_reason
                           : SidePanelEntryHideReason::kSidePanelClosed,
        /*suppress_animations=*/true,
        /*notify_will_hide=*/!notified_will_hide, restore_focus_to_contents);
    return;
  }

  side_panel->SetCurrentEntryType(entry->type());
  entry->set_last_open_trigger(open_trigger);
  side_panel->UpdateHorizontalAlignment(entry->key());

  if (entry->should_show_header()) {
    side_panel->AddHeaderView(std::make_unique<SidePanelHeader>(
        std::make_unique<SidePanelHeaderController>(
            &*browser_, side_panel_toolbar_pinning_controller_.get(), entry)));
  } else {
    side_panel->RemoveHeaderView();
  }

  content_wrapper->SetVisible(true);
  views::ViewTracker content_tracker(content_wrapper->AddChildView(
      content_view.has_value() ? std::move(content_view.value())
                               : entry->GetContent()));

  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }
  const std::optional<UniqueKey> previous_key = current_key();
  side_panel->Open(/*animated=*/!options.suppress_animations);
  SetCurrentKey(unique_key);
  zoom_helper_.SetShowingContent(content_tracker.view());

  auto* toolbar_button_provider = ToolbarButtonProvider::From(&*browser_);
  if (toolbar_button_provider &&
      toolbar_button_provider->GetPinnedToolbarActions()) {
    side_panel_toolbar_pinning_controller_->UpdateActiveState(
        entry->key(),
        side_panel_toolbar_pinning_controller_->ShouldShowActiveInToolbar(
            entry));
    // Notify active state change only if the entry ids for the side panel are
    // different. This is to ensure extensions container isn't notified if we
    // switch between different extensions side panels or between global to
    // contextual side panel of the same extension. Use `previous_key` rather
    // than `previous_entry` because the previous contextual entry may have
    // already been destroyed when its tab was closed.
    if (previous_key && previous_key->key.id() != entry->key().id()) {
      side_panel_toolbar_pinning_controller_->UpdateActiveState(
          previous_key->key, false);
    }
  }
  entry->OnEntryShown();
  if (previous_entry) {
    previous_entry->OnEntryHidden(hide_reason);
  }
  if (!IsSidePanelShowing() || *current_key() != unique_key ||
      side_panel->IsClosing()) {
    return;
  }
  if (ShouldFocusOnShow(options.focus_on_show, open_trigger) &&
      content_tracker.view()) {
    content_tracker.view()->RequestFocus();
  }

  side_panel->UpdateWidthOnEntryChanged();

  NotifyShownCallbacks();
}

void SidePanelCoordinator::ClearCachedEntryViews() {
  SidePanelRegistry::From(browser())->ClearCachedEntryViews();
  // Snapshot tab handles so re-entrant tab changes during view destruction
  // cannot invalidate iteration.
  for (tabs::TabHandle handle : base::ToVector(
           *browser_->GetTabStripModel(), &tabs::TabInterface::GetHandle)) {
    if (tabs::TabInterface* tab = handle.Get()) {
      SidePanelRegistry::From(tab)->ClearCachedEntryViews();
    }
  }
}

void SidePanelCoordinator::MaybeShowEntryOnTabStripModelChanged(
    SidePanelRegistry* old_contextual_registry,
    SidePanelRegistry* new_contextual_registry) {
  SidePanel* side_panel = GetSidePanel();
  CHECK(side_panel);
  // Show an entry in the following fallback order: new contextual registry's
  // active entry > active global entry > none (close the side panel).
  if (IsSidePanelShowing() && !side_panel->IsClosing()) {
    // Attempt to find a suitable entry to be shown after the tab switch and
    // if one is found, show it.
    if (std::optional<UniqueKey> unique_key = GetNewActiveKeyOnTabChanged()) {
      Show(unique_key.value(), SidePanelOpenTrigger::kTabChanged,
           DisplayOptions{.suppress_animations = true});
    } else {
      // If there is no suitable entry to be shown after the tab switch, cache
      // the view of the old contextual registry (if it was active), and close
      // the side panel.
      if (auto active_entry = old_contextual_registry
                                  ? old_contextual_registry->GetActiveEntry()
                                  : std::nullopt;
          active_entry.has_value() && IsSidePanelShowing() &&
          current_key()->tab_handle &&
          (*active_entry)->key() == current_key()->key) {
        base::WeakPtr<SidePanelEntry> weak_active_entry =
            (*active_entry)->GetWeakPtr();
        auto* content_wrapper = side_panel->GetContentParentView();
        CHECK(content_wrapper->children().size() == 1,
              base::NotFatalUntil::M162);
        auto current_entry_view = DetachContentView(content_wrapper);
        // Removing the child view can synchronously deregister and destroy the
        // entry before its view is cached.
        if (weak_active_entry) {
          weak_active_entry->CacheView(std::move(current_entry_view));
        }
      }
      Close(SidePanelEntryHideReason::kBackgrounded,
            /*suppress_animations=*/true);
    }
  } else if (auto active_entry = new_contextual_registry
                                     ? new_contextual_registry->GetActiveEntry()
                                     : std::nullopt;
             active_entry.has_value()) {
    Show({browser_->GetActiveTabInterface()->GetHandle(),
          (*active_entry)->key()},
         SidePanelOpenTrigger::kTabChanged,
         DisplayOptions{.suppress_animations = true});
  }
}

void SidePanelCoordinator::SetNoDelaysForTesting(bool no_delays_for_testing) {
  waiter()->SetNoDelaysForTesting(no_delays_for_testing);  // IN-TEST
}

void SidePanelCoordinator::OnViewVisibilityChanged(views::View* observed_view,
                                                   views::View* starting_from,
                                                   bool visible) {
  AssertReentrancyAllowed();
  SidePanel* side_panel = views::AsViewClass<SidePanel>(observed_view);
  CHECK(side_panel);

  // This method is called in 3 situations:
  //   (1) The SidePanel was previously invisible, and Show() is called. This is
  //   independent of the /*suppress_animations*/ parameter, and is re-entrant.
  //   (2) The SidePanel was previously visible and has finished becoming
  //   invisible. This is asynchronous if animated, and re-entrant if
  //   non-animated.
  //   (3) A parent view or widget changes its visibility state (e.g. window
  //   becomes visible).
  //   We currently only take action on (2). We use `current_key()` to
  //   distinguish (3) from (2). We use visibility to distinguish (1) from (2).
  if (observed_view->GetVisible() || !IsSidePanelShowing()) {
    return;
  }

  // Capture `previous_entry` and reset `current_key()` before teardown so
  // re-entrant callbacks observe a closed panel.
  base::WeakPtr<SidePanelEntry> previous_entry = GetCurrentEntry();
  const SidePanelEntryHideReason hide_reason =
      pending_hide_reason_.value_or(SidePanelEntryHideReason::kSidePanelClosed);
  pending_hide_reason_.reset();
  SetCurrentKey(std::nullopt);
  zoom_helper_.SetShowingContent(nullptr);

  // Reset active entry values for all observed registries and clear cache for
  // everything except remaining active entries (i.e. if another tab has an
  // active contextual entry).
  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }
  SidePanelRegistry::From(browser())->ResetActiveEntry();
  waiter()->ResetLoadingEntryIfNecessary();
  ClearCachedEntryViews();

  auto* content_wrapper = side_panel->GetContentParentView();
  if (!content_wrapper->children().empty()) {
    DetachContentView(content_wrapper);
  }
  side_panel->RemoveHeaderView();
  SidePanelMetrics::RecordSidePanelClosed(opened_timestamp());

  if (previous_entry) {
    previous_entry->OnEntryHidden(hide_reason);
  }
}

void SidePanelCoordinator::OnViewIsDeleting(views::View* observed_view) {
  side_panel_observation_.Reset();
}

void SidePanelCoordinator::ClosePromoAndMaybeNotifyUsed(
    const base::Feature& promo_feature,
    SidePanelEntryId promo_id,
    SidePanelEntryId actual_id) {
  auto* const user_education = BrowserUserEducationInterface::From(&*browser_);
  if (promo_id == actual_id) {
    user_education->NotifyFeaturePromoFeatureUsed(
        promo_feature, FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  } else {
    user_education->AbortFeaturePromo(promo_feature);
  }
}

SidePanel* SidePanelCoordinator::GetSidePanel() {
  return views::AsViewClass<SidePanel>(
      BrowserElementsViews::From(&*browser_)->GetView(kSidePanelElementId));
}

bool SidePanelCoordinator::NotifyEntryWillHide(
    SidePanel* side_panel,
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  ScopedDisallowReentrancy reentrancy_guard(this);
  bool cleared_focus = false;
  if (views::FocusManager* focus_manager = side_panel->GetFocusManager();
      focus_manager &&
      side_panel->Contains(focus_manager->GetStoredFocusView())) {
    if (IsSidePanelWidgetActive(side_panel)) {
      focus_manager->ClearFocus();
      cleared_focus = true;
    } else if (side_panel->Contains(focus_manager->GetFocusedView())) {
      // Avoid `ClearNativeFocus()` (`::SetFocus()` on Windows) while inactive;
      // `SetFocusedView(nullptr)` also clears stored focus.
      focus_manager->SetFocusedView(nullptr);
    } else {
      focus_manager->SetStoredFocusView(nullptr);
    }
  }
  entry->OnEntryWillHide(reason);
  return cleared_focus;
}

std::unique_ptr<views::View> SidePanelCoordinator::DetachContentView(
    views::View* content_wrapper) {
  ScopedDisallowReentrancy reentrancy_guard(this);
  return content_wrapper->RemoveChildViewT(content_wrapper->children().front());
}
