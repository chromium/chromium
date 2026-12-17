// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_data.h"

#include <string>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/collaboration/messaging/messaging_backend_service_factory.h"
#include "chrome/browser/ui/performance_controls/tab_resource_usage_tab_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/contents_observing_tab_feature.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/collaboration_messaging_tab_data.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "components/collaboration/public/messaging/messaging_backend_service.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "base/feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_tab_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace tabs {

namespace {

bool IsAgentTabAlert(std::optional<TabAlert> alert) {
  return alert == TabAlert::kAgentNeedsAttention ||
         alert == TabAlert::kAgentWorking || alert == TabAlert::kAgentDone;
}

std::optional<TabAlert> ComputeNonAgentAlertState(
    const TabAlertController& tab_alert_controller) {
  for (TabAlert alert : tab_alert_controller.GetAllActiveAlerts()) {
    if (!IsAgentTabAlert(alert)) {
      return alert;
    }
  }
  return std::nullopt;
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
AgentActivityState ToAgentActivityState(agents::TabActivityState state) {
  switch (state) {
    case agents::TabActivityState::kIdle:
    case agents::TabActivityState::kDone:
      return AgentActivityState::kNone;
    case agents::TabActivityState::kReading:
      return AgentActivityState::kViewing;
    case agents::TabActivityState::kWorking:
      return AgentActivityState::kWorking;
    case agents::TabActivityState::kPausedByUser:
    case agents::TabActivityState::kPausedByAgent:
    case agents::TabActivityState::kNeedsHumanInput:
      return AgentActivityState::kPaused;
  }
}

AgentIndicatorState ToAgentIndicatorState(agents::TabActivityState state) {
  switch (state) {
    case agents::TabActivityState::kIdle:
      return AgentIndicatorState::kNone;
    case agents::TabActivityState::kReading:
    case agents::TabActivityState::kWorking:
    case agents::TabActivityState::kPausedByAgent:
      return AgentIndicatorState::kWorking;
    case agents::TabActivityState::kNeedsHumanInput:
    case agents::TabActivityState::kPausedByUser:
      return AgentIndicatorState::kNeedsAttention;
    case agents::TabActivityState::kDone:
      return AgentIndicatorState::kDone;
  }
}

AgentTabIndicatorStyle ToAgentTabIndicatorStyle(
    agents::prefs::TabIndicatorStyle style) {
  switch (style) {
    case agents::prefs::TabIndicatorStyle::kRightOfTab:
      return AgentTabIndicatorStyle::kRightOfTab;
    case agents::prefs::TabIndicatorStyle::kLeftOfFavicon:
      return AgentTabIndicatorStyle::kLeftOfFavicon;
    case agents::prefs::TabIndicatorStyle::kAroundFavicon:
      return AgentTabIndicatorStyle::kAroundFavicon;
    case agents::prefs::TabIndicatorStyle::kAroundTab:
      return AgentTabIndicatorStyle::kAroundTab;
  }
}

PrefService* GetPrefsForTab(tabs::TabInterface* tab_interface) {
  content::WebContents* contents =
      tab_interface ? tab_interface->GetContents() : nullptr;
  Profile* profile =
      contents ? Profile::FromBrowserContext(contents->GetBrowserContext())
               : nullptr;
  return profile ? profile->GetPrefs() : nullptr;
}

bool IsAroundTabIndicatorSupported(const PrefService* prefs) {
  return base::FeatureList::IsEnabled(tabs::kTabStripUnification) ||
         (prefs && prefs->GetBoolean(prefs::kVerticalTabsEnabled));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

AgentActivityState ComputeAgentActivityState(
    tabs::TabInterface* tab_interface) {
  if (!tab_interface) {
    return AgentActivityState::kNone;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (agents::AgentTabController* controller =
          agents::AgentTabController::From(tab_interface)) {
    return ToAgentActivityState(controller->activity_state());
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  return AgentActivityState::kNone;
}

AgentIndicatorState ComputeAgentIndicatorState(
    tabs::TabInterface* tab_interface) {
  if (!tab_interface) {
    return AgentIndicatorState::kNone;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (agents::AgentTabController* controller =
          agents::AgentTabController::From(tab_interface)) {
    return ToAgentIndicatorState(controller->activity_state());
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  return AgentIndicatorState::kNone;
}

AgentTabIndicatorStyle ComputeAgentTabIndicatorStyle(
    tabs::TabInterface* tab_interface) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  PrefService* const prefs = GetPrefsForTab(tab_interface);
  agents::prefs::TabIndicatorStyle style =
      agents::prefs::GetTabIndicatorStyle(prefs);
  if (style == agents::prefs::TabIndicatorStyle::kAroundTab &&
      !IsAroundTabIndicatorSupported(prefs)) {
    style = agents::prefs::kDefaultTabIndicatorStyle;
  }
  return ToAgentTabIndicatorStyle(style);
#else
  return AgentTabIndicatorStyle::kRightOfTab;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

ui::ImageModel ComputeAgentIcon(tabs::TabInterface* tab_interface) {
  if (!tab_interface) {
    return ui::ImageModel();
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (agents::AgentTabController* controller =
          agents::AgentTabController::From(tab_interface)) {
    return controller->indicator_info().agent_icon;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  return ui::ImageModel();
}

}  // namespace

TabData TabData::FromTabInterface(tabs::TabInterface* tab_interface) {
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab_interface);

  TabData tab_data;
  if (tab_ui_helper) {
    tab_data.title = tab_ui_helper->GetTitle();
    tab_data.should_render_loading_title =
        tab_ui_helper->ShouldRenderLoadingTitle();
    tab_data.should_themify_favicon = tab_ui_helper->ShouldThemifyFavicon();
    tab_data.should_display_favicon =
        tab_interface->IsPinned() || tab_ui_helper->ShouldDisplayFavicon();
    tab_data.is_monochrome_favicon = tab_ui_helper->IsMonochromeFavicon();
    tab_data.favicon = tab_ui_helper->GetFavicon();
    tab_data.should_hide_throbber = tab_ui_helper->ShouldHideThrobber();
    tab_data.is_crashed = tab_ui_helper->IsCrashed();
    tab_data.should_display_url = tab_ui_helper->ShouldDisplayURL();
    tab_data.visible_url = tab_ui_helper->GetVisibleURL();
    tab_data.needs_attention = tab_ui_helper->needs_attention();
    tab_data.should_show_discard_status =
        tab_ui_helper->ShouldShowDiscardStatus();
    tab_data.discarded_memory_savings =
        tab_ui_helper->GetDiscardedMemorySavings();
    tab_data.network_state = tab_ui_helper->GetTabNetworkState();
    tab_data.is_tab_discarded = tab_ui_helper->IsDiscarded();
    tab_data.last_committed_url = tab_ui_helper->GetLastCommittedURL();
  }
  if (tab_alert_controller) {
    tab_data.alert_state = tab_alert_controller->GetAlertToShow();
    tab_data.non_agent_alert_state =
        ComputeNonAgentAlertState(*tab_alert_controller);
  }
  tab_data.agent_activity_state = ComputeAgentActivityState(tab_interface);
  tab_data.agent_indicator_state = ComputeAgentIndicatorState(tab_interface);
  tab_data.agent_tab_indicator_style =
      ComputeAgentTabIndicatorStyle(tab_interface);
  tab_data.agent_icon = ComputeAgentIcon(tab_interface);
  tab_data.pinned = tab_interface->IsPinned();
  tab_data.blocked = tab_interface->IsBlocked();

  ThumbnailTabHelper* const thumbnail_tab_helper =
      ThumbnailTabHelper::From(tab_interface);
  tab_data.thumbnail =
      thumbnail_tab_helper ? thumbnail_tab_helper->thumbnail() : nullptr;

  TabResourceUsageTabHelper* const tab_resource_usage_tab_helper =
      TabResourceUsageTabHelper::From(tab_interface);
  if (tab_resource_usage_tab_helper) {
    tab_data.tab_resource_usage =
        tab_resource_usage_tab_helper->resource_usage();
  }

  tab_groups::CollaborationMessagingTabData* collaboration_messaging =
      tab_groups::CollaborationMessagingTabData::From(tab_interface);
  tab_data.collaboration_messaging =
      collaboration_messaging ? collaboration_messaging->GetWeakPtr() : nullptr;

  return tab_data;
}

TabData::TabData() = default;
TabData::TabData(const TabData& other) = default;
TabData::TabData(TabData&& other) = default;
TabData::~TabData() = default;
TabData& TabData::operator=(const TabData& other) = default;
TabData& TabData::operator=(TabData&& other) = default;

bool TabData::operator==(const TabData& other) const {
  return title == other.title &&
         should_render_loading_title == other.should_render_loading_title &&
         should_themify_favicon == other.should_themify_favicon &&
         should_display_favicon == other.should_display_favicon &&
         is_monochrome_favicon == other.is_monochrome_favicon &&
         favicon == other.favicon &&
         should_hide_throbber == other.should_hide_throbber &&
         is_crashed == other.is_crashed &&
         should_display_url == other.should_display_url &&
         visible_url == other.visible_url &&
         needs_attention == other.needs_attention &&
         should_show_discard_status == other.should_show_discard_status &&
         discarded_memory_savings == other.discarded_memory_savings &&
         network_state == other.network_state &&
         is_tab_discarded == other.is_tab_discarded &&
         last_committed_url == other.last_committed_url &&
         alert_state == other.alert_state &&
         non_agent_alert_state == other.non_agent_alert_state &&
         agent_activity_state == other.agent_activity_state &&
         agent_indicator_state == other.agent_indicator_state &&
         agent_tab_indicator_style == other.agent_tab_indicator_style &&
         agent_icon == other.agent_icon && pinned == other.pinned &&
         blocked == other.blocked && thumbnail == other.thumbnail &&
         tab_resource_usage == other.tab_resource_usage;
}

std::optional<TabAlert> TabData::GetAlertStateForIndicator() const {
  if (agent_tab_indicator_style != AgentTabIndicatorStyle::kRightOfTab &&
      IsAgentTabAlert(alert_state)) {
    return non_agent_alert_state;
  }
  return alert_state;
}

TabDataObserver::TabDataObserver(TabInterface* tab_interface)
    : tab_interface_(tab_interface) {
  CHECK(tab_interface_);
  TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab_interface);
  tab_ui_change_subscription_ =
      tab_ui_helper->AddTabUIChangeCallback(base::BindRepeating(
          &TabDataObserver::OnTabUIChange, base::Unretained(this)));
  tabs::TabAlertController* const tab_alert_controller =
      tabs::TabAlertController::From(tab_interface);
  alert_change_subscription_ =
      tab_alert_controller->AddActiveAlertsChangedCallback(base::BindRepeating(
          &TabDataObserver::OnAlertsChanged, base::Unretained(this)));
  pinned_state_change_subscription_ =
      tab_interface_->RegisterPinnedStateChanged(base::BindRepeating(
          &TabDataObserver::OnPinnedStateChanged, base::Unretained(this)));
  blocked_state_change_subscription_ =
      tab_interface_->RegisterBlockedStateChanged(base::BindRepeating(
          &TabDataObserver::OnBlockedStateChanged, base::Unretained(this)));
  tab_discarded_subscription_ =
      tab_interface_->RegisterWillDiscardContents(base::BindRepeating(
          &TabDataObserver::OnTabDiscarded, base::Unretained(this)));
  tab_detached_subscription_ =
      tab_interface_->RegisterWillDetach(base::BindRepeating(
          &TabDataObserver::OnTabDetached, base::Unretained(this)));
  TabResourceUsageTabHelper* const tab_resource_usage_tab_helper =
      TabResourceUsageTabHelper::From(tab_interface_);
  tab_resource_usage_subscription_ =
      tab_resource_usage_tab_helper->AddResourceUsageChangeCallback(
          base::BindRepeating(&TabDataObserver::OnResourceUsageChanged,
                              base::Unretained(this)));

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (agents::AgentTabController* agent_tab_controller =
          agents::AgentTabController::From(tab_interface_)) {
    agent_indicator_info_subscription_ =
        agent_tab_controller->RegisterIndicatorInfoChangedCallback(
            base::BindRepeating(&TabDataObserver::OnAgentIndicatorInfoChanged,
                                base::Unretained(this)));
    if (PrefService* prefs = GetPrefsForTab(tab_interface_)) {
      agent_pref_change_registrar_.Init(prefs);
      auto on_style_changed =
          base::BindRepeating(&TabDataObserver::OnAgentTabIndicatorStyleChanged,
                              base::Unretained(this));
      agent_pref_change_registrar_.Add(agents::prefs::kAgentsTabIndicatorStyle,
                                       on_style_changed);
      agent_pref_change_registrar_.Add(prefs::kVerticalTabsEnabled,
                                       on_style_changed);
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  // Initialize the tab data.
  OnTabUIChange();
}

TabDataObserver::~TabDataObserver() = default;

base::CallbackListSubscription TabDataObserver::RegisterTabDataChangedCallback(
    base::RepeatingCallback<void(TabChangeType, const TabData&)> callback) {
  return tab_data_changed_callback_list_.Add(std::move(callback));
}

void TabDataObserver::NotifyTabDataChanged(TabChangeType change_type) {
  tab_data_changed_callback_list_.Notify(change_type, tab_data_);
}

void TabDataObserver::OnTabUIChange() {
  TabData updated_tab_data = TabData::FromTabInterface(tab_interface_);
  if (tab_data_ != updated_tab_data) {
    tab_data_ = updated_tab_data;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnAlertsChanged() {
  tabs::TabAlertController* const alert_controller =
      tabs::TabAlertController::From(tab_interface_);
  const std::optional<TabAlert> alert_to_show =
      alert_controller ? alert_controller->GetAlertToShow() : std::nullopt;
  const std::optional<TabAlert> non_agent_alert_state =
      alert_controller ? ComputeNonAgentAlertState(*alert_controller)
                       : std::nullopt;
  // Sync agent fields atomically so listeners do not observe a torn TabData
  // between TabAlertController and AgentTabController callbacks (and the
  // subsequent OnAgentIndicatorInfoChanged call is deduplicated).
  const AgentActivityState updated_activity_state =
      ComputeAgentActivityState(tab_interface_);
  const AgentIndicatorState updated_indicator_state =
      ComputeAgentIndicatorState(tab_interface_);
  const AgentTabIndicatorStyle updated_indicator_style =
      ComputeAgentTabIndicatorStyle(tab_interface_);
  const ui::ImageModel updated_agent_icon = ComputeAgentIcon(tab_interface_);
  if (tab_data_.alert_state != alert_to_show ||
      tab_data_.non_agent_alert_state != non_agent_alert_state ||
      tab_data_.agent_activity_state != updated_activity_state ||
      tab_data_.agent_indicator_state != updated_indicator_state ||
      tab_data_.agent_tab_indicator_style != updated_indicator_style ||
      tab_data_.agent_icon != updated_agent_icon) {
    tab_data_.alert_state = alert_to_show;
    tab_data_.non_agent_alert_state = non_agent_alert_state;
    tab_data_.agent_activity_state = updated_activity_state;
    tab_data_.agent_indicator_state = updated_indicator_state;
    tab_data_.agent_tab_indicator_style = updated_indicator_style;
    tab_data_.agent_icon = updated_agent_icon;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnPinnedStateChanged(tabs::TabInterface* tab_interface,
                                           bool new_pinned_state) {
  if (tab_data_.pinned != new_pinned_state) {
    tab_data_.pinned = new_pinned_state;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnBlockedStateChanged(tabs::TabInterface* tab_interface,
                                            bool new_blocked_state) {
  if (tab_data_.blocked != new_blocked_state) {
    tab_data_.blocked = new_blocked_state;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnTabDiscarded(tabs::TabInterface* tab_interface,
                                     content::WebContents* old_web_contents,
                                     content::WebContents* new_web_contents) {
  // Update the thumbnail because the thumbnail's delegate has changed after a
  // discard. TabFeatures has already recreated the helper for the new
  // contents: it subscribed to the discard callback list first.
  ThumbnailTabHelper* const thumbnail_tab_helper =
      ThumbnailTabHelper::From(tab_interface);
  scoped_refptr<ThumbnailImage> updated_thumbnail =
      thumbnail_tab_helper ? thumbnail_tab_helper->thumbnail() : nullptr;
  if (tab_data_.thumbnail != updated_thumbnail) {
    tab_data_.thumbnail = updated_thumbnail;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnTabDetached(tabs::TabInterface* tab_interface,
                                    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    tab_ui_change_subscription_ = base::CallbackListSubscription();
    alert_change_subscription_ = base::CallbackListSubscription();
    pinned_state_change_subscription_ = base::CallbackListSubscription();
    blocked_state_change_subscription_ = base::CallbackListSubscription();
    tab_detached_subscription_ = base::CallbackListSubscription();
    tab_resource_usage_subscription_ = base::CallbackListSubscription();

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    agent_indicator_info_subscription_ = base::CallbackListSubscription();
    agent_pref_change_registrar_.Reset();
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

    tab_interface_ = nullptr;
  }
}

void TabDataObserver::OnResourceUsageChanged(
    scoped_refptr<const ::TabResourceUsage> usage) {
  tab_data_.tab_resource_usage = usage;
  NotifyTabDataChanged(TabChangeType::kResourceUsageOnly);
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
void TabDataObserver::OnAgentIndicatorInfoChanged(
    const agents::TabIndicatorInfo& info) {
  const AgentActivityState updated_activity_state =
      ToAgentActivityState(info.state);
  const AgentIndicatorState updated_indicator_state =
      ToAgentIndicatorState(info.state);
  if (tab_data_.agent_activity_state != updated_activity_state ||
      tab_data_.agent_indicator_state != updated_indicator_state ||
      tab_data_.agent_icon != info.agent_icon) {
    tab_data_.agent_activity_state = updated_activity_state;
    tab_data_.agent_indicator_state = updated_indicator_state;
    tab_data_.agent_icon = info.agent_icon;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}

void TabDataObserver::OnAgentTabIndicatorStyleChanged() {
  if (!tab_interface_) {
    return;
  }
  const AgentTabIndicatorStyle updated_indicator_style =
      ComputeAgentTabIndicatorStyle(tab_interface_);
  if (tab_data_.agent_tab_indicator_style != updated_indicator_style) {
    tab_data_.agent_tab_indicator_style = updated_indicator_style;
    NotifyTabDataChanged(TabChangeType::kAll);
  }
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

}  // namespace tabs
