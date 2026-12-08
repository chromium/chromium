// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/tab_usage_recorder_browser_agent.h"

#import <UIKit/UIKit.h>

#import <array>

#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/timer/elapsed_timer.h"
#import "components/previous_session_info/previous_session_info.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "ios/chrome/app/application_delegate/startup_information.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/metrics/model/duo_layout_metrics.h"
#import "ios/chrome/browser/metrics/model/startup_metrics.h"
#import "ios/chrome/browser/prerender/model/prerender_tab_helper.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/web_extension/model/extension_service.h"
#import "ios/chrome/browser/web_extension/model/extension_service_factory.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "ui/base/page_transition_types.h"

namespace {

// Tracks whether the first page load has been recorded since app startup.
// It is global because startup metrics are recorded only once per app lifecycle
// across all browser windows and profiles.
bool g_first_page_loaded_recorded = false;

// Tracks whether the first navigation start has been recorded since app
// startup. It is global because startup metrics are recorded only once per app
// lifecycle across all browser windows and profiles.
bool g_first_navigation_started_recorded = false;

}  // namespace

TabUsageRecorderBrowserAgent::TabUsageRecorderBrowserAgent(Browser* browser)
    : BrowserUserData(browser), restore_start_time_(base::TimeTicks::Now()) {
  DCHECK(browser_->GetWebStateList()->empty());
  web_state_list_observation_.Observe(browser_->GetWebStateList());

  ProfileIOS* profile = browser_->GetProfile();
  session_restoration_service_observation_.Observe(
      SessionRestorationServiceFactory::GetForProfile(profile));

  // Register for backgrounding and foregrounding notifications. It is safe for
  // the block to capture a pointer to `this` as they are unregistered in the
  // destructor and thus the block are not called after the end of its lifetime.
  application_backgrounding_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIApplicationDidEnterBackgroundNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification*) {
                this->AppDidEnterBackground();
              }];

  application_foregrounding_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIApplicationWillEnterForegroundNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification*) {
                this->AppWillEnterForeground();
              }];
}

TabUsageRecorderBrowserAgent::~TabUsageRecorderBrowserAgent() {
  [[NSNotificationCenter defaultCenter]
      removeObserver:application_backgrounding_observer_];
  [[NSNotificationCenter defaultCenter]
      removeObserver:application_foregrounding_observer_];

  application_foregrounding_observer_ = nil;
  application_backgrounding_observer_ = nil;
}

void TabUsageRecorderBrowserAgent::InitialRestoredTabs(
    web::WebState* active_web_state,
    const std::vector<web::WebState*>& web_states) {
  // Do not set eviction reason on active tab since it will be reloaded without
  // being processed as a switch to the foreground tab.
  for (web::WebState* web_state : web_states) {
    if (web_state != active_web_state) {
      evicted_web_states_[web_state] =
          tab_usage_recorder::EVICTED_DUE_TO_COLD_START;
    }
  }
}

void TabUsageRecorderBrowserAgent::RecordTabSwitched(
    web::WebState* old_web_state,
    web::WebState* new_web_state) {
  // If a tab was created to be selected, and is selected shortly thereafter,
  // it should not add its state to the "kSelectedTabHistogramName" metric.
  // `web_state_created_selected_` is reset at the first tab switch seen after
  // it was created, regardless of whether or not it was the tab selected.
  const bool was_just_created = new_web_state == web_state_created_selected_;
  web_state_created_selected_ = nullptr;

  // Disregard reselecting the same tab, but only if the mode has not changed
  // since the last time this tab was selected.  I.e. going to incognito and
  // back to normal mode is an event we want to track, but simply going into
  // stack view and back out, without changing modes, isn't.
  if (new_web_state == old_web_state &&
      new_web_state != mode_switch_web_state_) {
    return;
  }
  mode_switch_web_state_ = nullptr;

  // Disregard opening a new tab with no previous tab. Or closing the last tab.
  if (!old_web_state || !new_web_state) {
    return;
  }

  ResetEvictedTab();

  if (ShouldIgnoreWebState(new_web_state) || was_just_created) {
    return;
  }

  // Should never happen.  Keeping the check to ensure that the prerender logic
  // is never overlooked, should behavior at the tab_model level change.
  DCHECK(!PrerenderTabHelper::FromWebState(new_web_state));

  tab_usage_recorder::TabStateWhenSelected web_state_state =
      ExtractWebStateState(new_web_state);
  if (web_state_state != tab_usage_recorder::IN_MEMORY) {
    // Keep track of the current 'evicted' tab.
    evicted_web_state_ = new_web_state;
    evicted_web_state_state_ = web_state_state;
    UMA_HISTOGRAM_COUNTS_1M(
        tab_usage_recorder::kPageLoadsBeforeEvictedTabSelected, page_loads_);
    ResetPageLoads();
  }

  UMA_HISTOGRAM_ENUMERATION(tab_usage_recorder::kSelectedTabHistogramName,
                            web_state_state,
                            tab_usage_recorder::TAB_STATE_COUNT);
}

void TabUsageRecorderBrowserAgent::RecordPrimaryBrowserChange(
    bool primary_browser) {
  web::WebState* active_web_state =
      browser_->GetWebStateList()->GetActiveWebState();
  if (primary_browser) {
    // User just came back to this tab model, so record a tab selection even
    // though the current tab was reselected.
    if (mode_switch_web_state_ == active_web_state) {
      RecordTabSwitched(active_web_state, active_web_state);
    }
  } else {
    // Keep track of the selected tab when this tab model is moved to
    // background. This way when the tab model is moved to the foreground, and
    // the current tab reselected, it is handled as a tab selection rather than
    // a no-op.
    mode_switch_web_state_ = active_web_state;
  }
}

void TabUsageRecorderBrowserAgent::RecordPageLoadStart(
    web::WebState* web_state) {
  if (!ShouldIgnoreWebState(web_state)) {
    page_loads_++;
    if (web_state->IsEvicted()) {
      // On the iPad, there is no notification that a tab is being re-selected
      // after changing modes.  This catches the case where the pre-incognito
      // selected tab is selected again when leaving incognito mode.
      if (mode_switch_web_state_ == web_state) {
        RecordTabSwitched(web_state, web_state);
      }
      if (evicted_web_state_ == web_state) {
        RecordRestoreStartTime();
      }
    }
  } else {
    ResetEvictedTab();
  }
}

void TabUsageRecorderBrowserAgent::RecordPageLoadDone(
    web::WebState* web_state) {
  if (!web_state) {
    return;
  }
  if (web_state == evicted_web_state_) {
    ResetEvictedTab();
  }
}

void TabUsageRecorderBrowserAgent::RecordReload(web::WebState* web_state) {
  if (!ShouldIgnoreWebState(web_state)) {
    page_loads_++;
  }
}

void TabUsageRecorderBrowserAgent::RendererTerminated(
    web::WebState* terminated_web_state,
    bool web_state_visible,
    bool application_active) {
  // Log the tab state for the termination.
  const tab_usage_recorder::RendererTerminationTabState web_state_state =
      application_active
          ? (web_state_visible
                 ? tab_usage_recorder::FOREGROUND_TAB_FOREGROUND_APP
                 : tab_usage_recorder::BACKGROUND_TAB_FOREGROUND_APP)
          : (web_state_visible
                 ? tab_usage_recorder::FOREGROUND_TAB_BACKGROUND_APP
                 : tab_usage_recorder::BACKGROUND_TAB_BACKGROUND_APP);

  UMA_HISTOGRAM_ENUMERATION(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      static_cast<int>(web_state_state),
      static_cast<int>(tab_usage_recorder::TERMINATION_TAB_STATE_COUNT));
  if (!web_state_visible) {
    if (WebStateAlreadyEvicted(terminated_web_state)) {
      // A web state may get notified multiple times that it's been evicted.
      // To avoid double-counting, don't do any further processing if this
      // happens.
      return;
    }
    evicted_web_states_[terminated_web_state] =
        tab_usage_recorder::EVICTED_DUE_TO_RENDERER_TERMINATION;
  }
  base::TimeTicks now = base::TimeTicks::Now();
  termination_timestamps_.push_back(now);

  // Log if a memory warning was seen recently.
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  BOOL saw_memory_warning =
      [defaults boolForKey:previous_session_info_constants::
                               kDidSeeMemoryWarningShortlyBeforeTerminating];

  // Log number of live tabs after the renderer termination. This count does not
  // include `terminated_web_state`.
  int live_web_states_count = GetLiveWebStatesCount();
  UMA_HISTOGRAM_COUNTS_100(
      tab_usage_recorder::kRendererTerminationAliveRenderers,
      live_web_states_count);

  UMA_HISTOGRAM_COUNTS_100(
      tab_usage_recorder::kRendererTerminationTotalTabCount,
      browser_->GetWebStateList()->count());

  // Clear `termination_timestamps_` of timestamps older than
  // `kSecondsBeforeRendererTermination` ago.
  base::TimeDelta seconds_before =
      base::Seconds(tab_usage_recorder::kSecondsBeforeRendererTermination);
  base::TimeTicks timestamp_boundary = now - seconds_before;
  while (termination_timestamps_.front() < timestamp_boundary) {
    termination_timestamps_.pop_front();
  }

  // Log number of recently alive tabs, where recently alive is defined to mean
  // alive within the past `kSecondsBeforeRendererTermination`.
  NSUInteger recently_live_web_states_count =
      live_web_states_count + termination_timestamps_.size();
  UMA_HISTOGRAM_COUNTS_100(
      tab_usage_recorder::kRendererTerminationRecentlyAliveRenderers,
      recently_live_web_states_count);

  ukm::SourceId source_id =
      ukm::GetSourceIdForWebStateDocument(terminated_web_state);
  if (source_id != ukm::kInvalidSourceId) {
    ukm::builders::IOS_RendererGone(source_id)
        .SetInForeground(web_state_state)
        .SetSawMemoryWarning(saw_memory_warning)
        .SetAliveRendererCount(live_web_states_count)
        .SetAliveRecentlyRendererCount(recently_live_web_states_count)
        .Record(ukm::UkmRecorder::Get());
  }
}

void TabUsageRecorderBrowserAgent::AppDidEnterBackground() {
  base::TimeTicks time_now = base::TimeTicks::Now();
  LOCAL_HISTOGRAM_TIMES(tab_usage_recorder::kTimeAfterLastRestore,
                        time_now - restore_start_time_);
  if (evicted_web_state_ &&
      evicted_web_state_reload_start_time_ != base::TimeTicks()) {
    ResetEvictedTab();
  }
}

void TabUsageRecorderBrowserAgent::AppWillEnterForeground() {
  restore_start_time_ = base::TimeTicks::Now();
}

void TabUsageRecorderBrowserAgent::ResetPageLoads() {
  page_loads_ = 0;
}

int TabUsageRecorderBrowserAgent::EvictedTabsMapSize() {
  return evicted_web_states_.size();
}

void TabUsageRecorderBrowserAgent::ResetAll() {
  ResetEvictedTab();
  ResetPageLoads();
  evicted_web_states_.clear();
  g_first_page_loaded_recorded = false;
  g_first_navigation_started_recorded = false;
}

void TabUsageRecorderBrowserAgent::RecordFirstStartupMetric(
    const std::string& base_histogram_name,
    std::optional<base::TimeDelta> duration) {
  id<StartupInformation> startup_information =
      browser_->GetSceneState().profileState.startupInformation;
  if (!startup_information || startup_information.isFirstRun ||
      startup_information.isLaunchedInBackground) {
    return;
  }
  if (!duration.has_value()) {
    // System was suspended during launch, discard the metric
    return;
  }
  bool web_extensions_were_loaded_at_startup = false;
  if (browser_->GetProfile()) {
    ExtensionService* extension_service =
        ExtensionServiceFactory::GetForProfile(browser_->GetProfile());
    if (extension_service) {
      web_extensions_were_loaded_at_startup =
          extension_service->WebExtensionsWereLoadedAtStartup();
    }
  }
  base::UmaHistogramMediumTimes(base_histogram_name, *duration);
  if (web_extensions_were_loaded_at_startup) {
    base::UmaHistogramMediumTimes(base_histogram_name + ".WithWebExtensions",
                                  *duration);
  } else {
    base::UmaHistogramMediumTimes(base_histogram_name + ".WithoutWebExtensions",
                                  *duration);
  }
}

void TabUsageRecorderBrowserAgent::RecordFirstPageLoad() {
  g_first_page_loaded_recorded = true;
  id<StartupInformation> startup_information =
      browser_->GetSceneState().profileState.startupInformation;
  if (!startup_information) {
    return;
  }
  RecordFirstStartupMetric("Startup.TimeFromMainToFirstPageLoaded",
                           [startup_information appLaunchTimer].Elapsed());
}

void TabUsageRecorderBrowserAgent::RecordFirstNavigationStart() {
  g_first_navigation_started_recorded = true;
  id<StartupInformation> startup_information =
      browser_->GetSceneState().profileState.startupInformation;
  if (!startup_information || startup_information.isFirstRun) {
    return;
  }

  base::LiveTicks now;
  const std::optional<base::TimeDelta> main_to_now_time =
      [startup_information appLaunchTimer].Elapsed(&now);
  const base::TimeDelta scene_connection_to_now_time =
      now - [startup_information firstSceneConnectionTime];

  RecordFirstStartupMetric("Startup.TimeFromMainToFirstNavigation",
                           main_to_now_time);
  RecordStartupLatencyMetric("Startup.FirstNavigationLatency",
                             startup_information, main_to_now_time,
                             scene_connection_to_now_time);
}

void TabUsageRecorderBrowserAgent::ResetEvictedTab() {
  evicted_web_state_ = nullptr;
  evicted_web_state_state_ = tab_usage_recorder::IN_MEMORY;
  evicted_web_state_reload_start_time_ = base::TimeTicks();
}

bool TabUsageRecorderBrowserAgent::ShouldIgnoreWebState(
    web::WebState* web_state) {
  // Do not count chrome:// urls to avoid data noise.  For example, if they were
  // counted, every new tab created would add noise to the page load count.
  return web_state->GetVisibleURL().SchemeIs(kChromeUIScheme);
}

bool TabUsageRecorderBrowserAgent::WebStateAlreadyEvicted(
    web::WebState* web_state) {
  auto iter = evicted_web_states_.find(web_state);
  return iter != evicted_web_states_.end();
}

tab_usage_recorder::TabStateWhenSelected
TabUsageRecorderBrowserAgent::ExtractWebStateState(web::WebState* web_state) {
  if (!web_state->IsEvicted()) {
    return tab_usage_recorder::IN_MEMORY;
  }

  auto iter = evicted_web_states_.find(web_state);
  if (iter != evicted_web_states_.end()) {
    tab_usage_recorder::TabStateWhenSelected web_state_state = iter->second;
    evicted_web_states_.erase(iter);
    return web_state_state;
  }

  return tab_usage_recorder::EVICTED;
}

void TabUsageRecorderBrowserAgent::RecordRestoreStartTime() {
  base::TimeTicks time_now = base::TimeTicks::Now();
  // Record the time delta since the last eviction reload was seen.
  LOCAL_HISTOGRAM_TIMES(tab_usage_recorder::kTimeBetweenRestores,
                        time_now - restore_start_time_);
  restore_start_time_ = time_now;
  evicted_web_state_reload_start_time_ = time_now;
}

int TabUsageRecorderBrowserAgent::GetLiveWebStatesCount() const {
  int count = 0;
  WebStateList* web_state_list = browser_->GetWebStateList();
  for (int index = 0; index < web_state_list->count(); ++index) {
    if (!web_state_list->GetWebStateAt(index)->IsEvicted()) {
      ++count;
    }
  }
  return count;
}

void TabUsageRecorderBrowserAgent::OnWebStateDestroyed(
    web::WebState* web_state) {
  if (web_state == web_state_created_selected_) {
    web_state_created_selected_ = nullptr;
  }

  if (web_state == evicted_web_state_) {
    evicted_web_state_ = nullptr;
  }

  if (web_state == mode_switch_web_state_) {
    mode_switch_web_state_ = nullptr;
  }

  auto evicted_web_states_iter = evicted_web_states_.find(web_state);
  if (evicted_web_states_iter != evicted_web_states_.end()) {
    evicted_web_states_.erase(evicted_web_states_iter);
  }

  web_state_observations_.RemoveObservation(web_state);
}

bool TabUsageRecorderBrowserAgent::IsTransitionBetweenDesktopAndMobileUserAgent(
    web::UserAgentType agent_type,
    web::UserAgentType other_agent_type) {
  if (agent_type == web::UserAgentType::NONE) {
    return false;
  }

  if (other_agent_type == web::UserAgentType::NONE) {
    return false;
  }

  return agent_type != other_agent_type;
}

bool TabUsageRecorderBrowserAgent::ShouldRecordPageLoadStartForNavigation(
    web::NavigationContext* navigation) {
  web::NavigationManager* navigation_manager =
      navigation->GetWebState()->GetNavigationManager();

  web::NavigationItem* last_committed_item =
      navigation_manager->GetLastCommittedItem();
  if (!last_committed_item) {
    // Opening a child window and loading URL there.
    // http://crbug.com/773160
    return false;
  }

  web::NavigationItem* pending_item = navigation_manager->GetPendingItem();
  if (pending_item) {
    if (IsTransitionBetweenDesktopAndMobileUserAgent(
            pending_item->GetUserAgentType(),
            last_committed_item->GetUserAgentType())) {
      // Switching between Desktop and Mobile user agent.
      return false;
    }
  }

  ui::PageTransition transition = navigation->GetPageTransition();
  if (!ui::PageTransitionIsNewNavigation(transition)) {
    // Back/forward navigation or reload.
    return false;
  }

  if ((transition & ui::PAGE_TRANSITION_CLIENT_REDIRECT) != 0) {
    // Client redirect.
    return false;
  }

  static constexpr auto kRecordedPageTransitionTypes =
      std::to_array<ui::PageTransition>({
          ui::PAGE_TRANSITION_TYPED,
          ui::PAGE_TRANSITION_LINK,
          ui::PAGE_TRANSITION_GENERATED,
          ui::PAGE_TRANSITION_AUTO_BOOKMARK,
          ui::PAGE_TRANSITION_FORM_SUBMIT,
          ui::PAGE_TRANSITION_KEYWORD,
          ui::PAGE_TRANSITION_KEYWORD_GENERATED,
      });

  for (const ui::PageTransition recorded_type : kRecordedPageTransitionTypes) {
    if (ui::PageTransitionCoreTypeIs(transition, recorded_type)) {
      return true;
    }
  }

  return false;
}

#pragma mark - WebStateObserver

void TabUsageRecorderBrowserAgent::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (PageTransitionCoreTypeIs(navigation_context->GetPageTransition(),
                               ui::PAGE_TRANSITION_RELOAD)) {
    RecordReload(web_state);
  }
  if (ShouldRecordPageLoadStartForNavigation(navigation_context)) {
    RecordPageLoadStart(web_state);
  }
  if (!g_first_navigation_started_recorded) {
    RecordFirstNavigationStart();
  }
}

void TabUsageRecorderBrowserAgent::PageLoaded(
    web::WebState* web_state,
    web::PageLoadCompletionStatus load_completion_status) {
  RecordPageLoadDone(web_state);
  if (!g_first_page_loaded_recorded) {
    RecordFirstPageLoad();
  }
  // Only counts loads the user sees, not those in background tabs.
  if (IsDuoVerticalBarSupported() &&
      load_completion_status == web::PageLoadCompletionStatus::SUCCESS &&
      web_state->IsVisible()) {
    RecordDuoLayoutOnPageLoad(browser_->GetSceneState().window);
  }
}

void TabUsageRecorderBrowserAgent::RenderProcessGone(web::WebState* web_state) {
  bool is_active;
  switch ([UIApplication sharedApplication].applicationState) {
    case UIApplicationStateActive:
      is_active = true;
      break;
    case UIApplicationStateInactive:
    case UIApplicationStateBackground:
      is_active = false;
      break;
  }
  RendererTerminated(web_state, web_state->IsVisible(), is_active);
}

void TabUsageRecorderBrowserAgent::WebStateDestroyed(web::WebState* web_state) {
  // TabUsageRecorder only watches WebState inserted in a WebStateList. The
  // WebStateList owns the WebStates it manages. TabUsageRecorder removes
  // itself from WebStates' WebStateObservers when notified by WebStateList
  // that a WebState is removed, so it should never notice WebStateDestroyed
  // event. Thus the implementation enforces this with NOTREACHED().
  NOTREACHED();
}

#pragma mark - WebStateListObserver

void TabUsageRecorderBrowserAgent::WebStateListDidChange(
    WebStateList* web_state_list,
    const WebStateListChange& change,
    const WebStateListStatus& status) {
  switch (change.type()) {
    case WebStateListChange::Type::kStatusOnly:
      // The activation is handled after this switch statement.
      break;
    case WebStateListChange::Type::kDetach: {
      const WebStateListChangeDetach& detach_change =
          change.As<WebStateListChangeDetach>();
      OnWebStateDestroyed(detach_change.detached_web_state());
      break;
    }
    case WebStateListChange::Type::kMove:
      // Do nothing when a WebState is moved.
      break;
    case WebStateListChange::Type::kReplace: {
      const WebStateListChangeReplace& replace_change =
          change.As<WebStateListChangeReplace>();
      OnWebStateDestroyed(replace_change.replaced_web_state());
      web_state_observations_.AddObservation(
          replace_change.inserted_web_state());
      break;
    }
    case WebStateListChange::Type::kInsert: {
      const WebStateListChangeInsert& insert_change =
          change.As<WebStateListChangeInsert>();
      web::WebState* inserted_web_state = insert_change.inserted_web_state();
      web_state_observations_.AddObservation(inserted_web_state);
      if (status.active_web_state_change()) {
        web_state_created_selected_ = inserted_web_state;
      }

      break;
    }
    case WebStateListChange::Type::kGroupCreate:
      // Do nothing when a group is created.
      break;
    case WebStateListChange::Type::kGroupVisualDataUpdate:
      // Do nothing when a tab group's visual data are updated.
      break;
    case WebStateListChange::Type::kGroupMove:
      // Do nothing when a tab group is moved.
      break;
    case WebStateListChange::Type::kGroupDelete:
      // Do nothing when a group is deleted.
      break;
  }

  if (status.active_web_state_change() &&
      change.type() != WebStateListChange::Type::kReplace) {
    RecordTabSwitched(status.old_active_web_state, status.new_active_web_state);
  }
}

#pragma mark - SessionRestorationObserver

void TabUsageRecorderBrowserAgent::WillStartSessionRestoration(
    Browser* browser) {
  // Nothing to do.
}

void TabUsageRecorderBrowserAgent::SessionRestorationFinished(
    Browser* browser,
    const std::vector<web::WebState*>& restored_web_states) {
  // Ignore the event if it does not correspond to the browser this
  // object is bound to (which can happen with the optimised session
  // storage code).
  if (browser != browser_) {
    return;
  }

  InitialRestoredTabs(browser_->GetWebStateList()->GetActiveWebState(),
                      restored_web_states);
}
