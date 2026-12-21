// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"

#include <utility>

#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/command_updater.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/lens/region_search/lens_region_search_controller.h"
#include "chrome/browser/lens/region_search/lens_region_search_helper.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_side_panel_coordinator.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/lens_overlay_homework_page_action_controller.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/grit/branded_strings.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"

namespace {

// TODO(crbug.com/382494946): Similar bespoke checks are used throughout the
// codebase. This should be factored out as a common util and other callsites
// converted to use this.
bool IsNewTabPage(content::WebContents* const web_contents) {
  // Use the committed entry (or the visible entry, if the committed entry is
  // the initial NavigationEntry).
  CHECK(web_contents);
  content::NavigationEntry* entry =
      web_contents->GetController().GetLastCommittedEntry();
  if (entry->IsInitialEntry()) {
    entry = web_contents->GetController().GetVisibleEntry();
  }
  const GURL& url = entry->GetURL();
  return search::IsWebUINewTabPageOrigin(url) ||
         search::NavEntryIsInstantNTP(web_contents, entry) ||
         search::IsSplitViewNewTabPage(url);
}

}  // namespace

namespace lens {

DEFINE_USER_DATA(LensOverlayEntryPointController);

// static
LensOverlayEntryPointController* LensOverlayEntryPointController::From(
    BrowserWindowInterface* browser_window_interface) {
  return LensOverlayEntryPointController::Get(
      browser_window_interface->GetUnownedUserDataHost());
}

// static
bool LensOverlayEntryPointController::IsEnabledOnInit(Profile* profile) {
  // Feature is disabled via finch.
  if (!lens::features::IsLensOverlayEnabled()) {
    return false;
  }

  // If Lens in contextual is enabled, the enterprise policy check is done
  // in the contextual search service for the `SearchContentSharing` policy.
  const PrefService* pref_service = profile->GetPrefs();
  if (contextual_tasks::GetEnableLensInContextualTasks()) {
    if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
            pref_service)) {
      return false;
    }
  } else {
    // Lens Overlay is disabled via the enterprise policy.
    lens::prefs::LensOverlaySettingsPolicyValue policy_value =
        static_cast<lens::prefs::LensOverlaySettingsPolicyValue>(
            pref_service->GetInteger(lens::prefs::kLensOverlaySettings));
    if (policy_value ==
        lens::prefs::LensOverlaySettingsPolicyValue::kDisabled) {
      return false;
    }
  }

  // Lens Overlay is only enabled if the user's default search engine is Google.
  if (lens::features::IsLensOverlayGoogleDseRequired() &&
      !lens::IsDefaultSearchProviderGoogleForLens(profile)) {
    return false;
  }

  // Finally, only enable the overlay if user meets our minimum RAM requirement.
  static int phys_mem_mb = base::SysInfo::AmountOfTotalPhysicalMemory().InMiB();
  return phys_mem_mb > lens::features::GetLensOverlayMinRamMb();
}

LensOverlayEntryPointController::LensOverlayEntryPointController(
    BrowserWindowInterface* browser_window_interface)
    : scoped_unowned_user_data_(
          browser_window_interface->GetUnownedUserDataHost(),
          *this) {}

void LensOverlayEntryPointController::Initialize(
    BrowserWindowInterface* browser_window_interface,
    CommandUpdater* command_updater,
    LocationBar* location_bar) {
  browser_window_interface_ = browser_window_interface;
  if (location_bar) {
    location_bar_observation_.Observe(location_bar);
  }

  pref_change_registrar_.Init(
      browser_window_interface_->GetProfile()->GetPrefs());
  pref_change_registrar_.Add(
      omnibox::kShowGoogleLensShortcut,
      base::BindRepeating(
          &LensOverlayEntryPointController::UpdatePageActionState,
          base::Unretained(this)));
  command_updater_ = command_updater;

  // Observe changes to fullscreen state.
  fullscreen_subscription_ =
      ExclusiveAccessManager::From(browser_window_interface_)
          ->fullscreen_controller()
          ->RegisterOnFullscreenStateChanged(base::BindRepeating(
              &LensOverlayEntryPointController::OnFullscreenStateChanged,
              base::Unretained(this)));

  // Observe changes to user's DSE.
  if (auto* const template_url_service =
          TemplateURLServiceFactory::GetForProfile(
              browser_window_interface_->GetProfile())) {
    template_url_service_observation_.Observe(template_url_service);
  }

  if (contextual_tasks::IsContextualTasksPinningV2LensToolbarButtonEnabled()) {
    // The toolbar entrypoint follows the active tab's Lens overlay and Lens
    // results.
    active_tab_subscription_ =
        browser_window_interface_->RegisterActiveTabDidChange(
            base::BindRepeating(
                &LensOverlayEntryPointController::OnActiveTabChanged,
                base::Unretained(this)));
    // The panel controller is created with the browser window, so it exists
    // by the time the toolbar initializes this.
    if (auto* const panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(
                browser_window_interface_)) {
      panel_controller_observation_.Observe(panel_controller);
    }
  }

  // Update all entry points.
  UpdateEntryPointsState(/*hide_if_needed=*/true);

  optimization_guide_decider_ =
      OptimizationGuideKeyedServiceFactory::GetForProfile(
          browser_window_interface_->GetProfile());
  if (optimization_guide_decider_) {
    optimization_guide_decider_->RegisterOptimizationTypes(
        {optimization_guide::proto::OptimizationType::
             LENS_OVERLAY_EDU_ACTION_CHIP_BLOCKLIST,
         optimization_guide::proto::OptimizationType::
             LENS_OVERLAY_EDU_ACTION_CHIP_ALLOWLIST});
  }
}

LensOverlayEntryPointController::~LensOverlayEntryPointController() = default;

bool LensOverlayEntryPointController::IsEnabled() const {
  // This class is initialized if and only if it is subscribed.
  if (!fullscreen_subscription_) {
    return false;
  }

  if (!IsEnabledOnInit(browser_window_interface_->GetProfile())) {
    return false;
  }

  if (BrowserWindowFullscreenController::IsLockedFullscreen(
          browser_window_interface_)) {
    return false;
  }

  // Disable in fullscreen without top-chrome.
  if (!lens::features::GetLensOverlayEnableInFullscreen()) {
    auto* const exclusive_access_manager =
        ExclusiveAccessManager::From(browser_window_interface_);
    if (exclusive_access_manager &&
        exclusive_access_manager->context()->IsFullscreen() &&
        (!browser_window_interface_->IsTabStripVisible() ||
         exclusive_access_manager->fullscreen_controller()
             ->IsWindowFullscreenForTabOrPending())) {
      return false;
    }
  }

  return true;
}

bool LensOverlayEntryPointController::AreVisible() const {
  return IsEnabled() && !IsOverlayActive();
}

void LensOverlayEntryPointController::UpdateEntryPointsState(
    bool hide_toolbar_entrypoint) {
  // This class is initialized if and only if it is subscribed.
  if (!fullscreen_subscription_) {
    return;
  }

  const bool enabled = IsEnabled();
  const bool visible = AreVisible();

  // Update the 3 dot menu entry point.
  command_updater_->UpdateCommandEnabled(IDC_CONTENT_CONTEXT_LENS_OVERLAY,
                                         visible);
  command_updater_->UpdateCommandEnabled(IDC_ASK_GOOGLE_ABOUT_THIS_PAGE,
                                         visible);

  // Update the pinnable toolbar entry point. Toolbar entry point is always
  // present, therefore, ignore the visibility check.
  if (auto* const toolbar_entry_point = GetToolbarEntrypoint()) {
    toolbar_entry_point->SetEnabled(enabled);
    if (hide_toolbar_entrypoint) {
      toolbar_entry_point->SetVisible(enabled);
    }
  }
  UpdatePageActionState();
  UpdateToolbarEntrypointSessionState();

  CHECK(browser_window_interface_);

  // `tab_interface` can be null early during browser startup.
  if (auto* tab_interface =
          browser_window_interface_->GetActiveTabInterface()) {
    LensOverlayHomeworkPageActionController::From(*tab_interface)
        ->UpdatePageActionIcon();
  }
}

void LensOverlayEntryPointController::
    ScheduleToolbarEntrypointSessionStateUpdate() {
  if (!contextual_tasks::IsContextualTasksPinningV2LensToolbarButtonEnabled()) {
    return;
  }
  // Callers invoke this mid-transition, before the overlay controller's state
  // is updated, so defer the update until the state has settled.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &LensOverlayEntryPointController::UpdateToolbarEntrypointSessionState,
          weak_ptr_factory_.GetWeakPtr()));
}

bool LensOverlayEntryPointController::IsUrlEduEligible(const GURL& url) const {
  if (!IsEnabled()) {
    return false;
  }

  if (!optimization_guide_decider_) {
    return false;
  }

  bool allowed_by_allowlist =
      optimization_guide_decider_->CanApplyOptimization(
          url,
          optimization_guide::proto::LENS_OVERLAY_EDU_ACTION_CHIP_BLOCKLIST,
          /*optimization_metadata=*/nullptr) ==
      optimization_guide::OptimizationGuideDecision::kTrue;
  bool allowed_by_blocklist =
      optimization_guide_decider_->CanApplyOptimization(
          url,
          optimization_guide::proto::LENS_OVERLAY_EDU_ACTION_CHIP_ALLOWLIST,
          /*optimization_metadata=*/nullptr) ==
      optimization_guide::OptimizationGuideDecision::kTrue;
  return allowed_by_allowlist && allowed_by_blocklist;
}

// static
void LensOverlayEntryPointController::InvokeAction(
    tabs::TabInterface* active_tab,
    const actions::ActionInvocationContext& context) {
  LensSearchController* search_controller =
      LensSearchController::From(active_tab);

  std::underlying_type_t<page_actions::PageActionTrigger> page_action_trigger =
      context.GetProperty(page_actions::kPageActionTriggerKey);
  // The Lens Overlay action item has different entry points that may trigger it
  // (e.g., toolbar, page action, etc.). Triggers from a page action will have a
  // valid PageActionTrigger property set.
  if (page_action_trigger != page_actions::kInvalidPageActionTrigger) {
    if (static_cast<page_actions::PageActionTrigger>(page_action_trigger) ==
            page_actions::PageActionTrigger::kKeyboard &&
        !lens::features::IsLensOverlayKeyboardSelectionEnabled()) {
      lens::LensRegionSearchController::From(
          active_tab->GetBrowserWindowInterface())
          ->Start(active_tab->GetContents(), /*use_fullscreen_capture=*/true,
                  /*is_google_default_search_provider=*/true,
                  lens::AmbientSearchEntryPoint::
                      LENS_OVERLAY_LOCATION_BAR_ACCESSIBILITY_FALLBACK);

    } else {
      lens::RecordAmbientSearchQuery(
          lens::AmbientSearchEntryPoint::LENS_OVERLAY_LOCATION_BAR);
      search_controller->OpenLensOverlay(
          lens::LensOverlayInvocationSource::kOmnibox);
      BrowserUserEducationInterface::From(
          active_tab->GetBrowserWindowInterface())
          ->NotifyNewBadgeFeatureUsed(lens::features::kLensOverlay);
    }
    return;
  }

  // Toggle the Lens overlay. There's no need to show or hide the side
  // panel as the overlay controller will handle that.
  const auto* entry_point_controller =
      lens::LensOverlayEntryPointController::From(
          active_tab->GetBrowserWindowInterface());
  CHECK(entry_point_controller);
  if (entry_point_controller->IsOverlayActive()) {
    search_controller->CloseLensAsync(
        lens::LensOverlayDismissalSource::kToolbar);
  } else {
    search_controller->OpenLensOverlay(
        lens::LensOverlayInvocationSource::kToolbar,
        /*should_show_csb=*/!contextual_tasks::
            AreContextualTasksUpdatedEntryPointsEnabled(
                active_tab->GetBrowserWindowInterface()->GetProfile()));
  }
}

void LensOverlayEntryPointController::OnLocationBarFocusChanged() {
  UpdatePageActionState();

  // `tab_interface` can be null early during browser startup.
  if (auto* tab_interface =
          browser_window_interface_->GetActiveTabInterface()) {
    // The controller may be null during tab destruction, which triggers the
    // focus change leading to this.
    if (auto* controller =
            LensOverlayHomeworkPageActionController::From(*tab_interface)) {
      controller->UpdatePageActionIcon();
    }
  }
}

void LensOverlayEntryPointController::OnFullscreenStateChanged() {
  // Disable the Lens entry points in the top chrome if there is no top bar in
  // Chrome. On Mac and ChromeOS, it is possible to hover over the top of the
  // screen to get the top bar back, but since does top bar does not stay
  // open, we need to disable those entry points.
  UpdateEntryPointsState(/*hide_toolbar_entrypoint=*/false);
}

void LensOverlayEntryPointController::OnTemplateURLServiceChanged() {
  // Possibly add/remove the entrypoints based on the new users default search
  // engine.
  UpdateEntryPointsState(/*hide_toolbar_entrypoint=*/true);
}

void LensOverlayEntryPointController::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

void LensOverlayEntryPointController::OnActiveTabChanged(
    BrowserWindowInterface* browser_window_interface) {
  // Fires before the side panel coordinator has swapped its contents for the
  // new tab, so defer reading the panel state.
  ScheduleToolbarEntrypointSessionStateUpdate();
}

void LensOverlayEntryPointController::UpdateToolbarEntrypointSessionState() {
  if (!contextual_tasks::IsContextualTasksPinningV2LensToolbarButtonEnabled()) {
    return;
  }
  // This class does nothing if not initialized.
  if (!browser_window_interface_) {
    return;
  }
  // The toolbar may not exist yet during browser startup, or at all for
  // non-normal browser types.
  auto* const toolbar_button_provider =
      ToolbarButtonProvider::From(browser_window_interface_);
  if (!toolbar_button_provider) {
    return;
  }
  auto* const pinned_toolbar_actions =
      toolbar_button_provider->GetPinnedToolbarActions();
  if (!pinned_toolbar_actions) {
    return;
  }

  // Highlight while the overlay is showing; show while the overlay or Lens
  // results are showing. On WebUI toolbars UpdateActionState also toggles
  // visibility, so only call it on change and let
  // ShowActionEphemerallyInToolbar have the final say.
  const bool should_highlight = IsEnabled() && IsOverlayShowing();
  if (pinned_toolbar_actions->IsActionHighlighted(
          kActionSidePanelShowLensOverlayResults) != should_highlight) {
    pinned_toolbar_actions->UpdateActionState(
        kActionSidePanelShowLensOverlayResults, should_highlight);
  }
  const bool show = IsLensOverlayOrResultsShowing();
  pinned_toolbar_actions->ShowActionEphemerallyInToolbar(
      kActionSidePanelShowLensOverlayResults, show);

  // The Contextual Tasks toolbar button depends on both the Lens overlay and
  // the Lens results, so let it follow every update.
  const bool results_showing = IsLensResultsShowing();
  const bool lens_state_changed = show != lens_overlay_or_results_showing_ ||
                                  results_showing != lens_results_showing_;
  lens_overlay_or_results_showing_ = show;
  lens_results_showing_ = results_showing;
  toolbar_entrypoint_updated_callbacks_.Notify(lens_state_changed);
}

base::CallbackListSubscription
LensOverlayEntryPointController::RegisterToolbarEntrypointUpdatedCallback(
    base::RepeatingCallback<void(bool)> callback) {
  return toolbar_entrypoint_updated_callbacks_.Add(std::move(callback));
}

bool LensOverlayEntryPointController::IsLensOverlayOrResultsShowing() const {
  if (!contextual_tasks::IsContextualTasksPinningV2LensToolbarButtonEnabled() ||
      !browser_window_interface_ || !IsEnabled()) {
    return false;
  }
  return IsOverlayShowing() || IsLensResultsShowing();
}

bool LensOverlayEntryPointController::IsLensResultsShowing() const {
  if (!contextual_tasks::IsContextualTasksPinningV2LensToolbarButtonEnabled() ||
      !browser_window_interface_ || !IsEnabled()) {
    return false;
  }
  const auto* const panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(
          browser_window_interface_);
  return panel_controller && panel_controller->IsPanelOpenForContextualTask() &&
         panel_controller->IsShowingLensResults();
}

void LensOverlayEntryPointController::OnSurfaceStateChanged(
    contextual_tasks::ContextualTasksPanelHost::SurfaceState state,
    contextual_tasks::ContextualTasksPanelHost::StateChangeReason reason) {
  // The side panel opened or closed, possibly on the Lens results page.
  ScheduleToolbarEntrypointSessionStateUpdate();
}

void LensOverlayEntryPointController::OnResultsPageChanged() {
  // The side panel may have moved onto or away from the Lens results page.
  ScheduleToolbarEntrypointSessionStateUpdate();
}

void LensOverlayEntryPointController::OnControllerDestroyed() {
  panel_controller_observation_.Reset();
}

bool LensOverlayEntryPointController::IsOverlayShowing() const {
  auto* active_tab = browser_window_interface_->GetActiveTabInterface();
  if (!active_tab) {
    return false;
  }
  LensSearchController* search_controller =
      LensSearchController::From(active_tab);
  // The overlay controller getter will throw a CHECK error if the
  // LensSearchController is not initialized.
  if (!search_controller || search_controller->IsOff() ||
      search_controller->IsClosing()) {
    return false;
  }
  auto* controller = search_controller->lens_overlay_controller();
  return controller && (controller->IsOverlayShowing() ||
                        controller->IsOverlayInitializing());
}

actions::ActionItem* LensOverlayEntryPointController::GetToolbarEntrypoint() {
  return actions::ActionManager::Get().FindAction(
      kActionSidePanelShowLensOverlayResults,
      /*scope=*/BrowserActions::From(browser_window_interface_)
          ->root_action_item());
}

void LensOverlayEntryPointController::UpdatePageActionState() {
  // This may not have been initialized (e.g. for non-normal browser types).
  if (!location_bar()) {
    return;
  }
  CHECK(browser_window_interface_);

  tabs::TabInterface* active_tab =
      browser_window_interface_->GetActiveTabInterface();
  // Possible during browser window initialization or teardown, or tab
  // detachment.
  // TODO(crbug.com/422807364): `UpdatePageActionState` shouldn't be called
  // during tab destruction in the first place, but there are multiple
  // TabFeatures that update UI (and therefore focus) during destruction of the
  // tab. Once these TabFeatures are updated to only modify UI during
  // `TabWillDetach` instead of the destructor, it should be safe to assume
  // that TabFeatures exists for the active tab.
  if (!active_tab || !active_tab->GetTabFeatures()) {
    return;
  }

  page_actions::PageActionController* page_action_controller =
      page_actions::PageActionController::From(active_tab);
  CHECK(page_action_controller);

  const actions::ActionId page_action_id =
      kActionSidePanelShowLensOverlayResults;

  if (!ShouldShowPageAction(active_tab)) {
    page_action_controller->Hide(page_action_id);
    return;
  }

  // No-ops if the overriding string is the same.
  page_action_controller->OverrideText(
      page_action_id,
      l10n_util::GetStringUTF16(IDS_CONTENT_LENS_OVERLAY_ENTRYPOINT_LABEL));

  page_action_controller->Show(page_action_id);
  page_action_controller->ShowSuggestionChip(page_action_id,
                                             {
                                                 .should_animate = false,
                                             });
}

bool LensOverlayEntryPointController::IsOverlayActive() const {
  // TODO(crbug.com/404941800): Rename this function to make it clear that it
  // checks both the overlay and the side panel being active.
  auto* active_tab = browser_window_interface_->GetActiveTabInterface();
  if (!active_tab) {
    return false;
  }

  LensSearchController* search_controller =
      LensSearchController::From(active_tab);
  // The side panel coordinator getter will throw a CHECK error if the
  // LensSearchController is not initialized. Check if it is active to avoid
  // crashing.
  if (!search_controller || search_controller->IsOff() ||
      search_controller->IsClosing()) {
    return false;
  }

  LensOverlaySidePanelCoordinator* side_panel_coordinator =
      search_controller->lens_overlay_side_panel_coordinator();
  if (side_panel_coordinator && side_panel_coordinator->IsEntryShowing()) {
    return true;
  }

  const auto* controller = search_controller->lens_overlay_controller();
  return controller && controller->IsOverlayActive();
}

bool LensOverlayEntryPointController::ShouldShowPageAction(
    tabs::TabInterface* active_tab) const {
  if (!AreVisible()) {
    return false;
  }

  // When the AIM page action is enabled, the Lens overlay entrypoint
  // in the Omnibox should be suppressed.
  const auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(
          browser_window_interface_->GetProfile());
  const auto* ai_mode_button_service =
      AiModeButtonServiceFactory::GetForProfile(
          browser_window_interface_->GetProfile());
  const auto* template_url_service = TemplateURLServiceFactory::GetForProfile(
      browser_window_interface_->GetProfile());
  if (OmniboxFieldTrial::IsAimOmniboxEntrypointEnabled(aim_eligibility_service,
                                                       ai_mode_button_service,
                                                       template_url_service)) {
    return false;
  }

  if (!browser_window_interface_->GetProfile()->GetPrefs()->GetBoolean(
          omnibox::kShowGoogleLensShortcut)) {
    return false;
  }

  if (!features::IsOmniboxEntryPointEnabled()) {
    return false;
  }

  if (!features::IsOmniboxEntrypointAlwaysVisible() &&
      !location_bar()->IsFocusWithin()) {
    return false;
  }

  // The overlay is unavailable on the NTP as it is unlikely to be useful to
  // users on the page. It would also appear immediately when a new tab or
  // window is created due to focus immediately jumping into the location bar.
  if (IsNewTabPage(active_tab->GetContents())) {
    return false;
  }

  return true;
}

}  // namespace lens
