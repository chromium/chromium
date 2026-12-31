// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_data_event_bridge.h"

#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/glic/browser_ui/tab_underline_controller.h"
#include "chrome/browser/ui/performance_controls/tab_resource_usage_collector.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/event_transformation.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom.h"
#include "components/tabs/public/tab_alert.h"

namespace tabs_api::tab_strip_model {

namespace {

class UnderlineUiDelegate : public glic::TabUnderlineController::UiDelegate {
 public:
  explicit UnderlineUiDelegate(base::RepeatingClosure on_changed)
      : on_changed_(std::move(on_changed)) {}
  ~UnderlineUiDelegate() override = default;

  void set_suppress_notifications(bool suppress) {
    suppress_notifications_ = suppress;
  }

  const TabUnderlineState& state() const { return state_; }

  // glic::TabUnderlineController::UiDelegate:
  void Show() override {
    pending_stop_notification_ = false;
    state_.phase = TabUnderlinePhase::kShowing;
    ++state_.cycle_seq;
    NotifyChanged();
  }

  void StopShowing() override {
    if (pending_stop_notification_ ||
        state_.phase == TabUnderlinePhase::kHidden) {
      return;
    }
    // Defer transitioning to kHidden by one task (unless notifications are
    // suppressed during initial setup) so
    // TabUnderlineController::ShowAndAnimateUnderline() (which calls
    // StopShowing() immediately followed by Show()) does not emit a transient
    // hidden state or expose kHidden in snapshots without mask->glic_underline.
    if (suppress_notifications_) {
      state_.phase = TabUnderlinePhase::kHidden;
      return;
    }
    pending_stop_notification_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&UnderlineUiDelegate::FlushPendingStop,
                                  weak_ptr_factory_.GetWeakPtr()));
  }

  void ResetAnimationCycle() override {
    if (!IsShowing()) {
      return;
    }
    ++state_.cycle_seq;
    NotifyChanged();
  }

  void StartRampingDown() override {
    if (!IsShowing()) {
      return;
    }
    // Mirror AnimatedEffectView::StartRampingDown(): leave `kShowing`
    // immediately so IsShowing() returns false during ramp-down and subsequent
    // user input cannot resurrect the underline on an unshared tab.
    // Note: `phase` remains `kRampingDown` until the next Show()/StopShowing(),
    // so clients should trigger the fade animation on
    // `phase: kShowing -> kRampingDown`.
    state_.phase = TabUnderlinePhase::kRampingDown;
    NotifyChanged();
  }

  bool IsShowing() const override {
    return state_.phase == TabUnderlinePhase::kShowing &&
           !pending_stop_notification_;
  }

  bool CanShow() const override { return true; }

 private:
  void FlushPendingStop() {
    if (!pending_stop_notification_) {
      return;
    }
    pending_stop_notification_ = false;
    state_.phase = TabUnderlinePhase::kHidden;
    NotifyChanged();
  }

  void NotifyChanged() {
    if (!suppress_notifications_) {
      on_changed_.Run();
    }
  }

  base::RepeatingClosure on_changed_;
  TabUnderlineState state_;
  bool suppress_notifications_ = false;
  bool pending_stop_notification_ = false;
  base::WeakPtrFactory<UnderlineUiDelegate> weak_ptr_factory_{this};
};

}  // namespace

struct TabDataEventBridge::TabObservation {
  base::CallbackListSubscription will_discard_subscription;
  std::unique_ptr<tabs::TabDataObserver> tab_data_observer;
  base::CallbackListSubscription tab_data_subscription;

  // Always subscribed when TabAlertController is present because
  // TabDataObserver only diffs the highest-priority alert.
  base::CallbackListSubscription alert_change_subscription;

  std::u16string last_accessible_name;
  std::vector<tabs::TabAlert> last_active_alerts;
  tabs::TabNetworkState last_network_state = tabs::TabNetworkState::kNone;
};

struct TabDataEventBridge::UnderlineObservation {
  // `underline_delegate` MUST outlive `underline_controller`.
  std::unique_ptr<UnderlineUiDelegate> underline_delegate;
  std::unique_ptr<glic::TabUnderlineController> underline_controller;
};

TabDataEventBridge::TabDataEventBridge(
    TabStripModelAdapterImpl& tab_strip_model_adapter,
    NotifyCallback notify_callback)
    : tab_strip_model_adapter_(tab_strip_model_adapter),
      notify_callback_(std::move(notify_callback)) {
  tab_strip_model_adapter_->SetTabUnderlineStateProvider(base::BindRepeating(
      &TabDataEventBridge::GetTabUnderlineState, base::Unretained(this)));
  // Ensure the singleton collector is started so TabResourceUsageTabHelper
  // receives periodic memory updates via TabDataObserver.
  TabResourceUsageCollector::Get();

  for (tabs::TabHandle handle : tab_strip_model_adapter_->GetTabs()) {
    ObserveTab(handle);
  }
}

TabDataEventBridge::~TabDataEventBridge() {
  underline_observations_.clear();
  tab_observations_.clear();
  tab_strip_model_adapter_->SetTabUnderlineStateProvider(base::NullCallback());
  discarding_tabs_.clear();
}

TabUnderlineState TabDataEventBridge::GetTabUnderlineState(
    tabs::TabHandle tab) const {
  auto it = underline_observations_.find(tab);
  if (it != underline_observations_.end()) {
    return it->second->underline_delegate->state();
  }
  return TabUnderlineState();
}

glic::TabUnderlineController::UiDelegate*
TabDataEventBridge::GetTabUnderlineUiDelegateForTesting(
    tabs::TabHandle tab) const {
  auto it = underline_observations_.find(tab);
  if (it != underline_observations_.end()) {
    return it->second->underline_delegate.get();
  }
  return nullptr;
}

void TabDataEventBridge::ObserveTab(tabs::TabHandle handle) {
  if (tab_observations_.contains(handle)) {
    return;
  }
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return;
  }

  auto obs = std::make_unique<TabObservation>();
  TabUIHelper* ui_helper = TabUIHelper::From(tab);
  tabs::TabAlertController* alert_controller =
      tabs::TabAlertController::From(tab);

  // Register before TabDataObserver so `discarding_tabs_` is populated before
  // TabDataObserver::OnTabDiscarded() runs.
  obs->will_discard_subscription = tab->RegisterWillDiscardContents(
      base::BindRepeating(&TabDataEventBridge::OnTabWillDiscardContents,
                          base::Unretained(this), handle));

  obs->tab_data_observer = std::make_unique<tabs::TabDataObserver>(tab);
  obs->tab_data_subscription =
      obs->tab_data_observer->RegisterTabDataChangedCallback(
          base::BindRepeating(&TabDataEventBridge::OnTabDataChanged,
                              base::Unretained(this), handle));

  // Register AFTER TabDataObserver so top-priority alert changes are handled
  // first by OnTabDataChanged() (which updates `last_active_alerts`), letting
  // OnTabAlertChanged() deduplicate them and only emit lower-priority changes.
  if (alert_controller) {
    obs->last_active_alerts = alert_controller->GetAllActiveAlerts();
    obs->alert_change_subscription =
        alert_controller->AddActiveAlertsChangedCallback(
            base::BindRepeating(&TabDataEventBridge::OnTabAlertChanged,
                                base::Unretained(this), handle));
  }

  obs->last_accessible_name =
      tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true);
  obs->last_network_state = ui_helper ? ui_helper->GetTabNetworkState()
                                      : tabs::TabNetworkState::kNone;

  if (!underline_observations_.contains(handle) &&
      converters::IsTabUnderlineEligible(tab)) {
    auto underline_obs = std::make_unique<UnderlineObservation>();
    underline_obs->underline_delegate = std::make_unique<UnderlineUiDelegate>(
        base::BindRepeating(&TabDataEventBridge::OnTabUnderlineStateChanged,
                            base::Unretained(this), handle));
    underline_obs->underline_delegate->set_suppress_notifications(true);
    underline_obs->underline_controller =
        std::make_unique<glic::TabUnderlineController>(handle);
    underline_obs->underline_controller->Initialize(
        underline_obs->underline_delegate.get());
    underline_obs->underline_controller->OnUiReady();
    underline_obs->underline_delegate->set_suppress_notifications(false);
    underline_observations_.emplace(handle, std::move(underline_obs));
  }

  tab_observations_.emplace(handle, std::move(obs));
}

void TabDataEventBridge::UnobserveTab(tabs::TabHandle handle) {
  discarding_tabs_.erase(handle);
  tab_observations_.erase(handle);
  underline_observations_.erase(handle);
}

void TabDataEventBridge::ObserveCollectionTabs(
    tabs::TabCollectionHandle collection_handle) {
  const tabs::TabCollection* collection = collection_handle.Get();
  if (!collection) {
    return;
  }
  for (tabs::TabInterface* tab : collection->GetTabsRecursive()) {
    if (tab) {
      ObserveTab(tab->GetHandle());
    }
  }
}

void TabDataEventBridge::HandleTabReplaced(tabs::TabHandle handle) {
  // Only reset `tab_observations_` so TabDataObserver refreshes cached
  // tab_data_ while `underline_observations_` stays intact across discard.
  discarding_tabs_.erase(handle);
  tab_observations_.erase(handle);
  ObserveTab(handle);
  notify_callback_.Run(
      events::ToTabReplacedEvent(*tab_strip_model_adapter_, handle));
}

bool TabDataEventBridge::IsLiveTab(tabs::TabHandle handle) const {
  return handle.Get() &&
         tab_strip_model_adapter_->GetIndexForHandle(handle).has_value();
}

void TabDataEventBridge::UpdateCachedAccessibleName(tabs::TabHandle handle) {
  auto it = tab_observations_.find(handle);
  if (it == tab_observations_.end()) {
    return;
  }
  if (tabs::TabInterface* tab = handle.Get()) {
    it->second->last_accessible_name =
        tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true);
  }
}

void TabDataEventBridge::UpdateCachedActiveAlerts(tabs::TabHandle handle) {
  auto it = tab_observations_.find(handle);
  if (it == tab_observations_.end()) {
    return;
  }
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return;
  }
  if (tabs::TabAlertController* alert_controller =
          tabs::TabAlertController::From(tab)) {
    it->second->last_active_alerts = alert_controller->GetAllActiveAlerts();
  }
}

bool TabDataEventBridge::UpdateCachedNetworkState(
    tabs::TabHandle handle,
    tabs::TabNetworkState network_state) {
  auto it = tab_observations_.find(handle);
  if (it == tab_observations_.end() ||
      it->second->last_network_state == network_state) {
    return false;
  }
  it->second->last_network_state = network_state;
  return true;
}

void TabDataEventBridge::MaybeNotifyTabDataEvent(tabs::TabHandle handle,
                                                 TabChangeType change_type) {
  UpdateCachedAccessibleName(handle);
  mojom::OnDataChangedEventPtr event =
      events::ToEvent(*tab_strip_model_adapter_, handle, change_type);
  if (event &&
      UpdateCachedNetworkState(handle, event->get_tab()->data.network_state)) {
    event->get_tab()->mask->network_state = true;
  }
  notify_callback_.Run(std::move(event));
}

void TabDataEventBridge::MaybeNotifyAccessibleNameChanged(
    tabs::TabHandle handle,
    bool verify_in_model) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab ||
      (verify_in_model &&
       !tab_strip_model_adapter_->GetIndexForHandle(handle).has_value())) {
    return;
  }
  std::u16string ax_label =
      tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true);
  auto it = tab_observations_.find(handle);
  if (it != tab_observations_.end()) {
    if (it->second->last_accessible_name == ax_label) {
      return;
    }
    it->second->last_accessible_name = std::move(ax_label);
  }
  notify_callback_.Run(events::ToEvent(*tab_strip_model_adapter_, handle,
                                       TabChangeType::kResourceUsageOnly));
}

void TabDataEventBridge::NotifyCollectionAccessibleNamesChanged(
    const tabs::TabCollection* collection,
    tabs::TabHandle exclude) {
  if (!collection) {
    return;
  }
  for (tabs::TabInterface* tab : collection->GetTabsRecursive()) {
    if (tab && tab->GetHandle() != exclude) {
      MaybeNotifyAccessibleNameChanged(tab->GetHandle(),
                                       /*verify_in_model=*/false);
    }
  }
}

void TabDataEventBridge::OnTabWillDiscardContents(
    tabs::TabHandle handle,
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  discarding_tabs_.insert(handle);
}

void TabDataEventBridge::OnTabDataChanged(tabs::TabHandle handle,
                                          TabChangeType change_type,
                                          const tabs::TabData& tab_data) {
  if (change_type == TabChangeType::kResourceUsageOnly) {
    MaybeNotifyAccessibleNameChanged(handle);
    return;
  }
  if (!IsLiveTab(handle)) {
    return;
  }
  // TabStripModelChange::kReplaced will emit ToTabReplacedEvent with kAll +
  // network_state right after DiscardContents() returns.
  if (change_type == TabChangeType::kAll && discarding_tabs_.contains(handle)) {
    return;
  }
  UpdateCachedActiveAlerts(handle);
  MaybeNotifyTabDataEvent(handle, change_type);
}

void TabDataEventBridge::OnTabAlertChanged(tabs::TabHandle handle) {
  if (!IsLiveTab(handle)) {
    return;
  }
  tabs::TabAlertController* alert_controller =
      tabs::TabAlertController::From(handle.Get());
  if (!alert_controller) {
    return;
  }
  std::vector<tabs::TabAlert> active_alerts =
      alert_controller->GetAllActiveAlerts();
  auto it = tab_observations_.find(handle);
  if (it != tab_observations_.end()) {
    if (it->second->last_active_alerts == active_alerts) {
      return;
    }
    it->second->last_active_alerts = std::move(active_alerts);
  }
  UpdateCachedAccessibleName(handle);
  notify_callback_.Run(
      events::ToAlertStateChangedEvent(*tab_strip_model_adapter_, handle));
}

void TabDataEventBridge::OnTabUnderlineStateChanged(tabs::TabHandle handle) {
  if (!IsLiveTab(handle)) {
    return;
  }
  notify_callback_.Run(
      events::ToUnderlineStateChangedEvent(*tab_strip_model_adapter_, handle));
}

}  // namespace tabs_api::tab_strip_model
