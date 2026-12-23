// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/optional_util.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_search_session_finder.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_auto_suggestion_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_thread_observer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_tab_restore_data.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/devtools/devtools_ui_bindings.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/url_util.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_onboarding_tooltip_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_specification.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/site_data/page_specific_site_data_dialog_controller.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/contextual_tasks/contextual_tasks_extensions_container.h"
#endif
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#endif
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/permissions/permission_request_manager.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "ui/native_theme/native_theme.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "ui/actions/actions.h"
#else
#include "chrome/browser/android/chrome_window_color_provider_delegate.h"
#include "chrome/browser/contextual_tasks/android/contextual_tasks_bridge.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/tab_helper.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

namespace {

#if !BUILDFLAG(IS_ANDROID)
std::string GetContextualTasksArmShortName() {
  using contextual_tasks::ExpandButtonOption;
  ExpandButtonOption expand_button = contextual_tasks::GetExpandButtonOption();
  bool lens_enabled = contextual_tasks::GetEnableLensInContextualTasks();
  bool tab_auto_chip = contextual_tasks::GetIsTabAutoSuggestionChipEnabled();

  if (expand_button == ExpandButtonOption::kSidePanelExpandButton) {
    if (lens_enabled && tab_auto_chip) {
      return "Arm 1";
    }
    if (!lens_enabled && tab_auto_chip) {
      return "Arm 3";
    }
    if (lens_enabled && !tab_auto_chip) {
      return "Arm 4";
    }
  } else if (expand_button == ExpandButtonOption::kToolbarCloseButton) {
    if (lens_enabled && tab_auto_chip &&
        !contextual_tasks::IsContextualTasksEphemeralEntryPointEnabled()) {
      return "Arm 5";
    }
    if (!lens_enabled && tab_auto_chip) {
      return "Arm 6";
    }
    if (lens_enabled && !tab_auto_chip) {
      return "Arm 7";
    }
    if (lens_enabled && tab_auto_chip &&
        contextual_tasks::IsContextualTasksEphemeralEntryPointEnabled()) {
      return "Arm 8";
    }
  }

  return "Default";
}
#endif  // !BUILDFLAG(IS_ANDROID)

void RefreshWebContentsUrlForDarkMode(content::WebContents* wc,
                                      bool only_if_cs_changed = false) {
  GURL url = wc->GetVisibleURL();
  if (url.is_empty()) {
    url = wc->GetLastCommittedURL();
  }
  if (only_if_cs_changed) {
    auto* ui_service = contextual_tasks::ContextualTasksUiServiceFactory::
        GetForBrowserContextIfExists(wc->GetBrowserContext());
    if (!ui_service || (!ui_service->IsValidSearchResultsPage(url) &&
                        !ui_service->IsAiUrl(url))) {
      return;
    }
  }
  const GURL updated_url = contextual_tasks::ContextualTasksUiService::
      AddRequiredSidePanelUrlChanges(url, wc);
  if (updated_url == url) {
    return;
  }
  if (only_if_cs_changed) {
    std::string old_cs;
    std::string new_cs;
    const bool has_old_cs = net::GetValueForKeyInQuery(url, "cs", &old_cs);
    const bool has_new_cs =
        net::GetValueForKeyInQuery(updated_url, "cs", &new_cs);
    if (has_old_cs == has_new_cs && old_cs == new_cs) {
      return;
    }
  }
  wc->GetController().LoadURL(updated_url, content::Referrer(),
                              ui::PAGE_TRANSITION_RELOAD, std::string());
}

std::unique_ptr<content::WebContents> CreateWebContents(
    BrowserWindowInterface* browser_window) {
  content::WebContents::CreateParams create_params(
      browser_window->GetProfile());
  // Unattached cached and background-rebuilt task `WebContents` must start
  // hidden so `PermissionRequestManager` treats them as inactive until they are
  // attached to the side panel view (`SetWebContents()` / `AddedToWidget()`).
  create_params.initially_hidden = true;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  webui::SetBrowserWindowInterface(web_contents.get(), browser_window);

#if !BUILDFLAG(IS_ANDROID)
  if (contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled()) {
    contextual_tasks::ContextualTasksWebView::ConfigureWebContentsBackground(
        web_contents.get(), browser_window->GetProfile());
  }
#else
  // At creation the ViewAndroid has no parent window yet, so
  // InitWebContentsColorProviderSource() is a no-op for regular profiles until
  // ThinWebView attaches it. Bind to the host window immediately when
  // available, falling back to InitWebContentsColorProviderSource() otherwise
  // (which binds Incognito-branded / enterprise-isolated singletons without a
  // redundant Default -> nullptr -> Default notification bounce).
  ui::BaseWindow* base_window = browser_window->GetWindow();
  if (ui::WindowAndroid* native_window =
          base_window ? base_window->GetNativeWindow() : nullptr) {
    ChromeWindowColorProviderDelegate::UpdateWebContentsColorProviderSource(
        web_contents.get(), native_window);
  } else {
    ChromeWindowColorProviderDelegate::InitWebContentsColorProviderSource(
        web_contents.get());
  }
#endif

  // Create PermissionRequestManager and PermissionRecoverySuccessRateTracker
  // explicitly for this WebContents. The permission bubble will anchor to
  // the browser window via BrowserWindowInterface.
  permissions::PermissionRequestManager::CreateForWebContents(
      web_contents.get());
  permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
      web_contents.get());

  // Create PageSpecificContentSettings for chip indicating which
  // permissions are being used currently.
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      web_contents.get(), std::make_unique<PageSpecificContentSettingsDelegate>(
                              web_contents.get()));
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // WebContents created here never go through TabHelpers::AttachTabHelpers(),
  // unlike the ones the panel adopts from a real tab via
  // TransferWebContentsFromTab(). The extensions menu, which can be opened
  // from the side panel's page info bubble, reads extension state for the
  // active WebContents through extensions::TabHelper and dereferences it
  // without a null check, so attach it explicitly.
  extensions::TabHelper::CreateForWebContents(web_contents.get());

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  // Register the task `WebContents` with the side panel's single location bar
  // and keep it inactive until displayed in an open panel.
  if (auto* controller = contextual_tasks::ContextualTasksPanelController::From(
          browser_window);
      controller && controller->permission_controller()) {
    controller->permission_controller()->RegisterWebContents(
        web_contents.get(), /*start_inactive=*/true);
  }

  return web_contents;
}

// Take a detached web contents and unset the embedder context data.
// Detached web contents will no longer have a TabInterface, but the
// embedder context data will still maintain a tab tracker that needs to
// be unset.
void SetBrowserWindowInterface(content::WebContents* web_contents,
                               BrowserWindowInterface* browser_window) {
  webui::SetTabInterface(web_contents, nullptr);
  webui::SetBrowserWindowInterface(web_contents, browser_window);
}

std::set<SessionID> GetAllTabIdsInTabList(TabListInterface* tab_list) {
  std::set<SessionID> tab_ids;
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    tab_ids.insert(sessions::SessionTabHelper::IdForTab(tab->GetContents()));
  }
  return tab_ids;
}

void RecordUserActionAndHistogram(const std::string& metric_name) {
  base::RecordAction(base::UserMetricsAction(metric_name.c_str()));
  base::UmaHistogramBoolean(metric_name, true);
}

void ResetSessionMetrics(
    contextual_tasks::ContextualTasksSidePanelCoordinator::WebContentsCacheItem&
        cache_item) {
  cache_item.link_click_count = 0;
  cache_item.last_link_click_time_ticks = base::TimeTicks();
  cache_item.query_submit_count = 0;
}

void RecordCacheItemSessionEndMetrics(
    contextual_tasks::ContextualTasksSidePanelCoordinator::WebContentsCacheItem&
        cache_item) {
  if (std::exchange(cache_item.has_open_session, false)) {
    base::UmaHistogramCounts100(
        "ContextualTasks.Session.LinkClickCount",
        base::saturated_cast<int>(cache_item.link_click_count));
    if (cache_item.entry_source ==
        contextual_tasks::ContextualTasksPanelController::EntrySource::
            kAbaOnRamp) {
      base::UmaHistogramCounts100(
          "ContextualTasks.Session.QuerySubmitCount.AbaOnRamp",
          base::saturated_cast<int>(cache_item.query_submit_count));
    }
  }
  ResetSessionMetrics(cache_item);

  if (cache_item.open_time_ticks.is_null()) {
    return;
  }

  const base::TimeDelta duration =
      base::TimeTicks::Now() - cache_item.open_time_ticks;
  base::UmaHistogramLongTimes("ContextualTasks.Session.Duration", duration);

  using EntrySource =
      contextual_tasks::ContextualTasksPanelController::EntrySource;
  switch (cache_item.entry_source) {
    case EntrySource::kAioToCobr:
      base::UmaHistogramLongTimes("ContextualTasks.Session.Duration.AioToCobr",
                                  duration);
      break;
    case EntrySource::kAbaOnRamp:
      base::UmaHistogramLongTimes("ContextualTasks.Session.Duration.AbaOnRamp",
                                  duration);
      break;
    case EntrySource::kEphemeralToolbarButton:
      base::UmaHistogramLongTimes(
          "ContextualTasks.Session.Duration.EphemeralToolbarButton", duration);
      break;
    case EntrySource::kPermanentToolbarButton:
      if (contextual_tasks::IsContextualTasksPinningV2Enabled()) {
        base::UmaHistogramLongTimes(
            "ContextualTasks.Session.Duration.PermanentToolbarButton",
            duration);
      } else {
        base::UmaHistogramLongTimes("ContextualTasks.Session.Duration.Other",
                                    duration);
      }
      break;
    case EntrySource::kLensOverlay:
      base::UmaHistogramLongTimes(
          "ContextualTasks.Session.Duration.LensOverlay", duration);
      break;
    case EntrySource::kAiModeLinkClick:
      base::UmaHistogramLongTimes(
          "ContextualTasks.Session.Duration.AiModeLinkClick", duration);
      break;
    case EntrySource::kAskGoogle:
      base::UmaHistogramLongTimes("ContextualTasks.Session.Duration.AskGoogle",
                                  duration);
      break;
    case EntrySource::kOther:
      base::UmaHistogramLongTimes("ContextualTasks.Session.Duration.Other",
                                  duration);
      break;
  }
  cache_item.open_time_ticks = base::TimeTicks();
}

std::vector<tabs::TabHandle> FilterValidTabHandlesForSharing(
    const std::vector<tabs::TabHandle>& tab_handles,
    const Profile* expected_profile) {
  std::vector<tabs::TabHandle> valid_tab_handles;
  for (tabs::TabHandle tab_handle : tab_handles) {
    tabs::TabInterface* tab = contextual_tasks::GetTabForProfile(
        tab_handle.raw_value(), expected_profile);
    if (!tab || !tab->GetContents()) {
      continue;
    }
    if (contextual_tasks::IsUrlValidForContextSharing(
            tab->GetContents()->GetLastCommittedURL()) &&
        !std::ranges::contains(valid_tab_handles, tab_handle)) {
      valid_tab_handles.push_back(tab_handle);
    }
  }
  return valid_tab_handles;
}

std::vector<tabs::TabHandle> BuildTabsToAttachWithActiveTab(
    BrowserWindowInterface* browser_window,
    const std::vector<tabs::TabHandle>& valid_tab_handles) {
  std::vector<tabs::TabHandle> tabs_to_attach;
  if (TabListInterface* tab_list = TabListInterface::From(browser_window)) {
    if (tabs::TabInterface* active_tab = tab_list->GetActiveTab();
        active_tab && active_tab->GetContents() &&
        contextual_tasks::IsUrlValidForContextSharing(
            active_tab->GetContents()->GetLastCommittedURL())) {
      tabs_to_attach.push_back(active_tab->GetHandle());
    }
  }
  for (tabs::TabHandle tab_handle : valid_tab_handles) {
    if (!std::ranges::contains(tabs_to_attach, tab_handle)) {
      tabs_to_attach.push_back(tab_handle);
    }
  }
  return tabs_to_attach;
}

}  // namespace

namespace contextual_tasks {

class ContextualTasksSidePanelCoordinator::SidePanelWebContentsObserver
    : public content::WebContentsObserver {
 public:
  SidePanelWebContentsObserver(content::WebContents* web_contents,
                               PaintCallback on_fcp_callback,
                               base::RepeatingClosure on_navigation_callback)
      : content::WebContentsObserver(web_contents),
        on_fcp_callback_(std::move(on_fcp_callback)),
        on_navigation_callback_(std::move(on_navigation_callback)) {}
  ~SidePanelWebContentsObserver() override = default;

  // content::WebContentsObserver:
  void DidFirstVisuallyNonEmptyPaint() override {
    if (on_fcp_callback_ && web_contents()) {
      std::move(on_fcp_callback_).Run(web_contents());
    }
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame()) {
      return;
    }
    if (navigation_handle->HasCommitted() && on_navigation_callback_) {
      on_navigation_callback_.Run();
    }
    if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
      return;
    }
    auto* ui_service =
        ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
            web_contents()->GetBrowserContext());
    const bool is_zero_state =
        ui_service &&
        ContextualTasksUI::IsZeroState(navigation_handle->GetURL(), ui_service);
    RecordContextualTasksNavigationMetrics(navigation_handle, is_zero_state);
  }

#if BUILDFLAG(IS_ANDROID)
  void OnColorProviderChanged() override {
    // On Android, an attached WebContents's color mode comes from its window
    // delegate (pinned on attach) rather than immediately following
    // NativeTheme. When the window attaches or updates its color provider after
    // a theme/OS toggle, re-sync the URL's `cs=` parameter here even if the
    // coordinator's profile-level `is_dark_mode_` already flipped earlier.
    // Guard on a valid Search/AI URL and an actual `cs` change because
    // OnColorProviderChanged() also fires on ThinWebView re-attach and
    // non-dark-mode color updates, while AddRequiredSidePanelUrlChanges() also
    // inserts missing viewport params (`biw`/`bih`) without checking URL type.
    if (!IsContextualTasksSidePanelRearchitectureEnabled() || !web_contents() ||
        web_contents()->IsBeingDestroyed() ||
        !web_contents()->GetTopLevelNativeWindow()) {
      return;
    }
    RefreshWebContentsUrlForDarkMode(web_contents(),
                                     /*only_if_cs_changed=*/true);
  }
#endif

 private:
  PaintCallback on_fcp_callback_;
  base::RepeatingClosure on_navigation_callback_;
};

ContextualTasksSidePanelCoordinator::WebContentsCacheItem::WebContentsCacheItem(
    std::unique_ptr<content::WebContents> wc,
    bool open,
    PaintCallback on_fcp_callback,
    base::RepeatingClosure on_navigation_callback)
    : web_contents(std::move(wc)),
      is_open(open),
      has_open_session(open),
      last_active_time_ticks(base::TimeTicks::Now()),
      // Only start timing an open session if the panel starts open, so closed
      // cache items do not record session duration on cleanup or teardown.
      open_time_ticks(open ? base::TimeTicks::Now() : base::TimeTicks()),
      web_contents_observer(
          web_contents ? std::make_unique<SidePanelWebContentsObserver>(
                             web_contents.get(),
                             std::move(on_fcp_callback),
                             std::move(on_navigation_callback))
                       : nullptr) {}
ContextualTasksSidePanelCoordinator::WebContentsCacheItem::
    ~WebContentsCacheItem() = default;

DEFINE_USER_DATA(ContextualTasksPanelController);

ContextualTasksSidePanelCoordinator::ContextualTasksSidePanelCoordinator(
    BrowserWindowInterface* browser_window,
    ActiveTaskContextProvider* active_task_context_provider,
    EntryPointEligibilityManager* eligibility_manager)
    : ContextualTasksSidePanelCoordinator(
          browser_window,
          ContextualTasksPanelHost::Create(browser_window),
          active_task_context_provider,
          eligibility_manager) {}

ContextualTasksSidePanelCoordinator::ContextualTasksSidePanelCoordinator(
    BrowserWindowInterface* browser_window,
    std::unique_ptr<ContextualTasksPanelHost> contextual_tasks_panel_host,
    ActiveTaskContextProvider* active_task_context_provider,
    EntryPointEligibilityManager* eligibility_manager)
    : browser_window_(browser_window),
      permission_controller_(
          std::make_unique<ContextualTasksPermissionController>(
              browser_window)),
      contextual_tasks_panel_host_(std::move(contextual_tasks_panel_host)),
      contextual_tasks_service_(ContextualTasksServiceFactory::GetForProfile(
          browser_window->GetProfile())),
      contextual_search_service_(ContextualSearchServiceFactory::GetForProfile(
          browser_window->GetProfile())),
      pref_service_(browser_window->GetProfile()->GetPrefs()),
      active_task_context_provider_(active_task_context_provider),
      scoped_unowned_user_data_(browser_window->GetUnownedUserDataHost(),
                                *this) {
#if !BUILDFLAG(IS_ANDROID)
  onboarding_controller_ =
      std::make_unique<ContextualTasksOnboardingTooltipController>(
          browser_window, browser_window->GetProfile());
#endif
  active_task_context_provider_->SetContextualTasksPanelController(this);
  TabListInterface::From(browser_window_)->AddTabListInterfaceObserver(this);
  contextual_tasks_panel_host_->AddObserver(this);

  // Observe web sign-out so that an open panel is reset to a signed-out zero
  // state instead of continuing to show the signed-out account's thread.
  {
    Profile* profile = browser_window_->GetProfile();
    if (signin::IdentityManager* identity_manager =
            IdentityManagerFactory::GetForProfile(profile)) {
      identity_manager_observation_.Observe(identity_manager);
      is_signed_in_to_web_ = !identity_manager->GetAccountsInCookieJar()
                                  .GetPotentiallyInvalidSignedInAccounts()
                                  .empty();
    } else if (profile && profile->IsOffTheRecord()) {
      if (content::StoragePartition* partition =
              profile->GetDefaultStoragePartition()) {
        partition->GetCookieManagerForBrowserProcess()->AddCookieChangeListener(
            GaiaUrls::GetInstance()->secure_google_url(), std::nullopt,
            otr_cookie_listener_receiver_.BindNewPipeAndPassRemote());
      }
      CheckOffTheRecordSigninCookie();
    }
  }

  if (Profile* profile = browser_window_->GetProfile()) {
    is_dark_mode_ = contextual_tasks::ShouldUseDarkModeForProfile(profile);
    if (ThemeService* theme_service =
            ThemeServiceFactory::GetForProfile(profile)) {
      theme_service_observation_.Observe(theme_service);
    }
  }
  if (ui::NativeTheme* native_theme =
          ui::NativeTheme::GetInstanceForNativeUi()) {
    native_theme_observation_.Observe(native_theme);
  }

  if (eligibility_manager) {
    eligibility_change_subscription_ =
        eligibility_manager->RegisterOnEntryPointEligibilityChanged(
            base::BindRepeating(
                &ContextualTasksSidePanelCoordinator::OnEligibilityChange,
                weak_ptr_factory_.GetWeakPtr()));
  }
}

ContextualTasksSidePanelCoordinator::~ContextualTasksSidePanelCoordinator() {
  theme_service_observation_.Reset();
  native_theme_observation_.Reset();
  for (auto& observer : observers_) {
    observer.OnControllerDestroyed();
  }
  active_task_context_provider_->SetContextualTasksPanelController(nullptr);
  TabListInterface::From(browser_window_)->RemoveTabListInterfaceObserver(this);
  contextual_tasks_panel_host_->RemoveObserver(this);

  RecordSessionEndMetrics();
}

ContextualTasksUiService* ContextualTasksSidePanelCoordinator::GetUiService()
    const {
  return ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
      browser_window_->GetProfile());
}

ContextualTasksPermissionController*
ContextualTasksSidePanelCoordinator::permission_controller() {
  return permission_controller_.get();
}

void ContextualTasksSidePanelCoordinator::AnnounceAlert(
    const std::u16string& text) {
  contextual_tasks_panel_host_->AnnounceAlert(text);
}

gfx::Size ContextualTasksSidePanelCoordinator::GetContentViewportSize() const {
  return contextual_tasks_panel_host_->GetContentViewportSize();
}

// static
ContextualTasksPanelController* ContextualTasksPanelController::From(
    BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

// static
bool ContextualTasksPanelController::IsWebContentsInPanel(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser) {
    return false;
  }
  auto* controller = From(browser);
  if (!controller) {
    return false;
  }
  if (controller->GetActiveWebContents() == web_contents) {
    return true;
  }
  for (auto* wc : controller->GetPanelWebContentsList()) {
    if (wc == web_contents) {
      return true;
    }
  }
  return false;
}

void ContextualTasksSidePanelCoordinator::RecordTimeToFirstContentfulPaint(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  WebContentsCacheItem* cache_item =
      GetWebContentsCacheItemForWebContents(web_contents);
  if (cache_item && !cache_item->first_contentful_paint_recorded &&
      !cache_item->open_time_ticks.is_null()) {
    base::TimeDelta elapsed =
        base::TimeTicks::Now() - cache_item->open_time_ticks;
    base::UmaHistogramMediumTimes(
        "ContextualTasks.SidePanel.TimeToFirstContentfulPaint", elapsed);
    cache_item->first_contentful_paint_recorded = true;
  }
}

void ContextualTasksSidePanelCoordinator::RecordTimeToHandshakeComplete(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  WebContentsCacheItem* cache_item =
      GetWebContentsCacheItemForWebContents(web_contents);
  if (cache_item && !cache_item->time_to_handshake_complete_recorded &&
      !cache_item->open_time_ticks.is_null()) {
    base::TimeDelta elapsed =
        base::TimeTicks::Now() - cache_item->open_time_ticks;
    base::UmaHistogramMediumTimes(
        "ContextualTasks.SidePanel.TimeToHandshakeComplete", elapsed);
    cache_item->time_to_handshake_complete_recorded = true;
  }
}

void ContextualTasksSidePanelCoordinator::Show(
    bool transition_from_tab,
    omnibox::ChromeAimEntryPoint entry_point,
    bool use_no_animation,
    std::optional<base::TimeTicks> open_time_ticks,
    std::optional<EntrySource> entry_source_override) {
  // Block showing the side panel while the window is locked.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return;
  }

  closing_metrics_.reset();

  // Increment the impression count and attempt to show the HaTS survey.
  int impression_count =
      pref_service_->GetInteger(prefs::kContextualTasksNextPanelOpenCount);
#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(
          features::kHappinessTrackingSurveysForDesktopNextPanel) &&
      impression_count >= 1) {
    HatsService* hats_service =
        HatsServiceFactory::GetForProfile(browser_window_->GetProfile(),
                                          /* create_if_necessary = */ true);
    if (hats_service) {
      std::string experiment_id = GetContextualTasksArmShortName();

      hats_service->LaunchDelayedSurvey(
          kHatsSurveyTriggerNextPanel, 90000, {},
          {{"Experiment ID", experiment_id},
           {"ContextualTasksExpandButtonOptions",
            GetExpandButtonOption() ==
                    ExpandButtonOption::kSidePanelExpandButton
                ? "side-panel-expand-button"
                : "toolbar-close-button"},
           {"ContextualTasksEnableLensInContextualTasks",
            GetEnableLensInContextualTasks() ? "true" : "false"},
           {"ContextualTasksTabAutoSuggestionChipEnabled",
            GetIsTabAutoSuggestionChipEnabled() ? "true" : "false"}});
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  pref_service_->SetInteger(prefs::kContextualTasksNextPanelOpenCount,
                            impression_count + 1);

  tabs::TabInterface* active_tab_interface =
      TabListInterface::From(browser_window_)->GetActiveTab();
  CHECK(active_tab_interface);
  std::optional<ContextualTask> existing_task = GetCurrentTask();
  const bool is_pending_error_page =
      IsPendingErrorPageTask(base::OptionalToPtr(existing_task));
  const bool is_new_ui_service_task =
      existing_task.has_value() &&
      !task_id_to_web_contents_cache_.contains(existing_task->GetTaskId()) &&
      GetUiService() &&
      (GetUiService()
           ->GetCreationUrlForTask(existing_task->GetTaskId())
           .has_value() ||
       GetUiService()->IsTaskWaitingForUrl(existing_task->GetTaskId()) ||
       is_pending_error_page);
  const bool is_continuing_existing_thread =
      contextual_tasks::IsContextualTasksPinningV2Enabled() &&
      entry_point == omnibox::ChromeAimEntryPoint::
                         DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON &&
      !is_opening_in_zero_state_ && existing_task.has_value() &&
      !is_new_ui_service_task;

  ContextualTasksPanelController::EntrySource entry_source;
  if (entry_source_override.has_value()) {
    entry_source = *entry_source_override;
  } else if (entry_point ==
             omnibox::ChromeAimEntryPoint::
                 DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT) {
    entry_source = ContextualTasksPanelController::EntrySource::kLensOverlay;
  } else if (entry_point ==
             omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK) {
    entry_source = ContextualTasksPanelController::EntrySource::kAioToCobr;
  } else if (entry_point ==
             omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH) {
    entry_source = ContextualTasksPanelController::EntrySource::kAbaOnRamp;
  } else if (is_continuing_existing_thread) {
    entry_source =
        ContextualTasksPanelController::EntrySource::kPermanentToolbarButton;
  } else if (entry_point == omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE ||
             entry_point == omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_APP_MENU_ASK_GOOGLE ||
             entry_point ==
                 omnibox::ChromeAimEntryPoint::
                     DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP) {
    entry_source = ContextualTasksPanelController::EntrySource::kAskGoogle;
  } else if (entry_point == omnibox::ChromeAimEntryPoint::
                                DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON) {
    entry_source =
        ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton;
  } else if (transition_from_tab) {
    entry_source =
        ContextualTasksPanelController::EntrySource::kAiModeLinkClick;
  } else {
    entry_source = ContextualTasksPanelController::EntrySource::kOther;
  }

  CloseLensSessionIfActive(active_tab_interface, entry_point, entry_source);

  // Track whether this open session is reopening a previously collapsed panel
  // for a task that already existed before this call via a toolbar button: the
  // pinned button continuing an existing thread under Pinning v2, or the
  // ephemeral button, which only ever reopens an existing task. Fresh
  // zero-state opens, other entry points, and threads selected from thread
  // history are excluded.
  const bool is_reopened_via_pinned_toolbar_button =
      is_continuing_existing_thread;
  const bool is_reopened_via_ephemeral_toolbar_button =
      !is_reopened_via_pinned_toolbar_button &&
      entry_source == ContextualTasksPanelController::EntrySource::
                          kEphemeralToolbarButton &&
      existing_task.has_value() && !is_opening_in_zero_state_;
  const bool is_reopened_via_toolbar_button =
      is_reopened_via_pinned_toolbar_button ||
      is_reopened_via_ephemeral_toolbar_button;

  if (!existing_task) {
    // If no task is found, create a new task and associate it with the active
    // tab.
    ContextualTask task = contextual_tasks_service_->CreateTask();
    if (auto* ui_service = GetUiService()) {
      ui_service->AssociateWebContentsToTask(
          active_tab_interface->GetContents(), task.GetTaskId());
    }
  }

  MaybeCreateCachedWebContents(
      is_continuing_existing_thread
          ? omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT
          : entry_point);
  if (std::optional<ContextualTask> task = GetCurrentTask()) {
    auto it = task_id_to_web_contents_cache_.find(task->GetTaskId());
    if (it != task_id_to_web_contents_cache_.end()) {
      it->second->entry_source = entry_source;
      it->second->entry_point = entry_point;
      it->second->last_active_time_ticks = base::TimeTicks::Now();
      it->second->open_time_ticks =
          open_time_ticks.value_or(base::TimeTicks::Now());
      it->second->first_contentful_paint_recorded = false;
      it->second->time_to_handshake_complete_recorded = false;
      it->second->has_open_session = true;
      ResetSessionMetrics(*it->second);
    }
  }
  UpdateWebContentsForActiveTab();
  // `Show()` on a panel that's already visible doesn't make the host report
  // `kVisible` again, so re-attribute the visible time from here on to the new
  // entry point.
  RestartShownDurationSegmentIfEntryPointChanged();
#if !BUILDFLAG(IS_ANDROID)
  onboarding_controller_->SetEntryPoint(entry_point);
#endif

  ContextualTasksPanelHost::AnimationStyle animation_style =
      ContextualTasksPanelHost::AnimationStyle::kStandard;
  if (use_no_animation) {
    animation_style = ContextualTasksPanelHost::AnimationStyle::kNoAnimation;
  } else if (transition_from_tab) {
    animation_style =
        ContextualTasksPanelHost::AnimationStyle::kTransitionFromTab;
  }

  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    SetErrorPageVisible(is_pending_error_page);
  }
  // Showing the panel can synchronously activate the window and run
  // deactivation callbacks that close the active tab (crbug.com/598943890).
  // `OnActiveTabChanged()` then already reconciles the panel for whichever tab
  // became active, so stop here instead of applying this open's state (open
  // state, composebox focus, nudge) to a tab this call never targeted. Compare
  // through a `TabHandle`, which resolves to null once the tab is destroyed.
  const tabs::TabHandle active_tab_handle = active_tab_interface->GetHandle();
  contextual_tasks_panel_host_->Show(animation_style);
  if (TabListInterface::From(browser_window_)->GetActiveTab() !=
      active_tab_handle.Get()) {
    return;
  }
  // Mark the shown `WebContents` active only when the host confirms the panel
  // opened, failing closed otherwise.
  if (permission_controller_ && IsPanelOpenForContextualTask()) {
    permission_controller_->SetActiveWebContents(GetActiveWebContents());
  }

#if !BUILDFLAG(IS_ANDROID)
  // Feature engagement session notice and IPH trigger checks.
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForBrowserContext(
          browser_window_->GetProfile());
  if (tracker) {
    tracker->NotifyEvent("contextual_tasks_session_started");

    // Increment post-onboarding session count if it has been explicitly
    // initialized (>= 0).
    int post_onboarding_sessions =
        pref_service_->GetInteger(kContextualTasksSessionCountPostOnboarding);
    // Ask Google entry points show the Ask Google privacy notice instead of the
    // onboarding tooltip, and accepting it does not initialize the count.
    // Treat that acknowledgement as onboarding so these users can still reach
    // the pinning promo.
    if (post_onboarding_sessions < 0 &&
        pref_service_->GetInteger(kContextualTasksAskGTooltipDismissedCount) >
            0) {
      post_onboarding_sessions = 0;
    }
    if (post_onboarding_sessions >= 0) {
      post_onboarding_sessions++;
      pref_service_->SetInteger(kContextualTasksSessionCountPostOnboarding,
                                post_onboarding_sessions);
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  UpdateOpenState(/*is_open=*/true);
  UpdateContextualTaskUI();
  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    if (auto* web_ui_interface = GetWebUiInterface(active_web_contents)) {
      web_ui_interface->FocusComposebox();
    }
    if (is_reopened_via_toolbar_button) {
      if (IsContextualTasksSidePanelRearchitectureEnabled()) {
        // Skip the reopen message if the Search page has not connected yet
        // (e.g. the WebContents was just created or rebuilt). Otherwise it
        // would be queued on the unconnected page and dropped on commit.
        auto* user_data = ContextualTasksWebContentsUserData::FromWebContents(
            active_web_contents);
        if (user_data &&
            (user_data->IsServiceWorkerPortConnected() ||
             user_data->GetPageSearchDebugState().is_handshake_complete)) {
          lens::ClientToSearchMessage message;
          message.mutable_on_reopened_via_toolbar_button()
              ->set_toolbar_button_type(
                  is_reopened_via_pinned_toolbar_button
                      ? lens::ClientToSearchMessage::
                            OnReopenedViaToolbarButton::PINNED
                      : lens::ClientToSearchMessage::
                            OnReopenedViaToolbarButton::EPHEMERAL);
          user_data->PostSearchMessage(message);
        }
      } else if (auto* web_ui_interface =
                     GetWebUiInterface(active_web_contents);
                 web_ui_interface && web_ui_interface->IsInitComplete()) {
        // The page handler may not be bound yet if the WebUI was recreated.
        lens::ClientToAimMessage message;
        message.mutable_on_reopened_via_toolbar_button()
            ->set_toolbar_button_type(
                is_reopened_via_pinned_toolbar_button
                    ? lens::OnReopenedViaToolbarButton::PINNED
                    : lens::OnReopenedViaToolbarButton::EPHEMERAL);
        web_ui_interface->PostAimMessage(message);
      }
    }
  }
  ObserveWebContentsOnActiveTab();
  NotifyActiveTaskContextProvider();

#if !BUILDFLAG(IS_ANDROID)
  // Hide the GLIC nudge when the panel is opened.
  if (auto* glic_nudge_controller =
          glic::GlicNudgeController::From(browser_window_)) {
    glic_nudge_controller->UpdateNudgeLabel(
        active_tab_interface->GetContents(), "", std::nullopt,
        glic::GlicNudgeActivity::kNudgeIgnoredOpenedContextualTasksSidePanel,
        base::DoNothing());
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ContextualTasksSidePanelCoordinator::Close() {
  const bool scoped_to_tab = ShouldScopeSidePanelStateToTab();
  const std::optional<ContextualTask> current_task = GetCurrentTask();
  const bool is_open_on_other_tab =
      scoped_to_tab && current_task.has_value() &&
      IsPanelOpenOnOtherTabOfTask(current_task->GetTaskId());

  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    if (auto* permission_request_manager =
            permissions::PermissionRequestManager::FromWebContents(
                active_web_contents);
        permission_request_manager &&
        permission_request_manager->IsRequestInProgress()) {
#if BUILDFLAG(IS_ANDROID)
      // On Android, `PermissionPromptAndroid` uses `kKeepPromptAlive` (so
      // hiding the WebContents does not dismiss the modal dialog) and
      // reopening the panel does not call `WasShown()`, so keep dismissing
      // via `Ignore()`.
      permission_request_manager->Ignore(/*prompt_options=*/std::monostate());
#else
      // When the side panel rearchitecture is disabled, prompts anchor to the
      // main browser window's omnibox rather than side panel toolbar chips, so
      // keep dismissing them on close unless another tab still shows the shared
      // task. Otherwise, skip `Ignore()` and let `ContextualTasksWebView`
      // teardown hide the `WebContents` so eligible requests stay pending.
      if (!IsContextualTasksSidePanelRearchitectureEnabled() &&
          !is_open_on_other_tab) {
        permission_request_manager->Ignore(/*prompt_options=*/std::monostate());
      }
#endif
    }
    if (!closing_metrics_.has_value()) {
      if (WebContentsCacheItem* cache_item =
              GetWebContentsCacheItemForWebContents(active_web_contents)) {
        // Save the entry source and link click state so that they can be logged
        // in `OnSurfaceStateChanged()`.
        closing_metrics_.emplace(ClosingMetrics{
            .entry_source = cache_item->entry_source,
            .had_link_click = cache_item->link_click_count > 0,
            .time_since_last_link_click =
                cache_item->last_link_click_time_ticks.is_null()
                    ? std::nullopt
                    : std::make_optional(
                          base::TimeTicks::Now() -
                          cache_item->last_link_click_time_ticks),
        });
      }
    }
  }
  UpdateOpenState(/*is_open=*/false);
  // Invalidate pending chip clicks and deactivate the panel `WebContents`
  // before closing the host so capture stops even if `OnSurfaceStateChanged()`
  // fires asynchronously.
  if (permission_controller_) {
    permission_controller_->InvalidateChipTokens();
    permission_controller_->SetActiveWebContents(nullptr);
  }
  SetErrorPageVisible(false);
  contextual_tasks_panel_host_->Close(
      ContextualTasksPanelHost::AnimationStyle::kStandard);
  MaybeRemoveImplicitTabContext();
  Observe(nullptr);

#if !BUILDFLAG(IS_ANDROID)
  onboarding_controller_->CloseBubble();
#endif

  if (active_task_context_provider_) {
    active_task_context_provider_->ClearAllLocalTabUnderlines();
  }

  NotifyActiveTaskContextProvider();

  // Only end the current task's session (unless another tab of the task still
  // shows the panel when scoped to the tab), leaving other tasks' open panels
  // intact.
  if (!current_task) {
    RecordSessionEndMetrics();
  } else if (!is_open_on_other_tab) {
    if (auto it =
            task_id_to_web_contents_cache_.find(current_task->GetTaskId());
        it != task_id_to_web_contents_cache_.end() && it->second) {
      RecordCacheItemSessionEndMetrics(*it->second);
    }
    const bool any_panel_still_open =
        !tasks_pending_panel_rebuild_.empty() ||
        std::ranges::any_of(task_id_to_web_contents_cache_,
                            [](const auto& entry) {
                              return entry.second && entry.second->is_open;
                            });
    if (!any_panel_still_open) {
      if (in_cobrowsing_session_) {
        base::UmaHistogramBoolean("ContextualTasks.Session.Completed", true);
      }
      in_cobrowsing_session_ = false;
    }
  }

  if (scoped_to_tab) {
    // Only disassociate the active tab so that other tabs associated with the
    // current task keep their open panel and thread.
    DisassociateActiveTabOnClose();
  } else {
    // Disassociate all tabs associated with the current task on close so that
    // re-opening the panel always starts a fresh zero-state thread regardless
    // of which associated tab is active.
    DisassociateAllTabsFromCurrentTask();
  }
  CleanUpUnusedWebContents();

  // When scoped to the tab, `CleanUpUnusedWebContents()` already removed the
  // WebContents if no other tab is associated with its task.
  if (!scoped_to_tab && !ShouldPreserveTaskOnClose()) {
    if (content::WebContents* active_web_contents = GetActiveWebContents()) {
      MaybeDetachWebContents(active_web_contents);
      for (auto it = task_id_to_web_contents_cache_.begin();
           it != task_id_to_web_contents_cache_.end(); ++it) {
        if (it->second->web_contents.get() == active_web_contents) {
          task_id_to_web_contents_cache_.erase(it);
          break;
        }
      }
    }
  }
}

void ContextualTasksSidePanelCoordinator::CloseAllForLockedFullscreen() {
  // Locked fullscreen only exists on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
  for (auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (!cache_item || !cache_item->web_contents) {
      continue;
    }
    if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
      if (auto* permission_request_manager =
              permissions::PermissionRequestManager::FromWebContents(
                  cache_item->web_contents.get());
          permission_request_manager &&
          permission_request_manager->IsRequestInProgress()) {
        permission_request_manager->Ignore(/*prompt_options=*/std::monostate());
      }
    }
    MaybeRemoveImplicitTabContext(cache_item->web_contents.get());
    cache_item->is_open = false;
  }

  if (permission_controller_) {
    permission_controller_->InvalidateChipTokens();
    permission_controller_->SetActiveWebContents(nullptr);
  }
  SetErrorPageVisible(false);
  onboarding_controller_->CloseBubble();

  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    MaybeDetachWebContents(active_web_contents);
  }
  if (IsPanelOpenForContextualTask()) {
    contextual_tasks_panel_host_->Close(
        ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  }
  Observe(nullptr);

  if (active_task_context_provider_) {
    active_task_context_provider_->ClearAllLocalTabUnderlines();
  }

  RecordSessionEndMetrics();
  task_id_to_web_contents_cache_.clear();
  tasks_pending_panel_rebuild_.clear();
  tabs_with_closed_panel_.clear();

  NotifyActiveTaskContextProvider();
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void ContextualTasksSidePanelCoordinator::OpenInZeroState() {
  // Block starting a new zero-state session while the window is locked.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return;
  }

  // Disassociate only the active tab from its current task so that Show()
  // creates a fresh zero-state task for this tab, without affecting any
  // background tabs that may still be associated with the previous task.
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  if (tab_list) {
    tabs::TabInterface* active_tab_interface = tab_list->GetActiveTab();
    if (active_tab_interface && active_tab_interface->GetContents()) {
      DisassociateTabFromTask(active_tab_interface->GetContents());
    }
  }

  if (active_task_context_provider_) {
    active_task_context_provider_->ClearAllLocalTabUnderlines();
  }

  MaybeRemoveImplicitTabContext();
  if (content::WebContents* active_contents = GetActiveWebContents()) {
    MaybeDetachWebContents(active_contents);
  }

  CleanUpUnusedWebContents();
  bool is_pinned =
      contextual_tasks::IsContextualTasksPinButtonInToolbarEnabled() &&
      contextual_tasks::GetEffectivePinState(browser_window_->GetProfile());

  base::AutoReset<bool> opening_in_zero_state(&is_opening_in_zero_state_, true);
  // Pass the entry source explicitly, since `Show()` can't infer it for a new
  // thread
  Show(/*transition_from_tab=*/false,
       is_pinned ? omnibox::ChromeAimEntryPoint::
                       DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON
                 : omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
       /*use_no_animation=*/false, /*open_time_ticks=*/std::nullopt,
       is_pinned ? ContextualTasksPanelController::EntrySource::
                       kPermanentToolbarButton
                 : ContextualTasksPanelController::EntrySource::
                       kEphemeralToolbarButton);
}

void ContextualTasksSidePanelCoordinator::OpenUrlInNewTab(const GURL& url) {
  base::AutoReset<bool> opening_tab_from_panel_ui(
      &is_opening_tab_from_panel_ui_, true);
  NavigateParams params(browser_window_->GetProfile(), url,
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.browser = browser_window_;
  Navigate(&params);
}

bool ContextualTasksSidePanelCoordinator::MoveActiveTabToNewThreadIfShared() {
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  ContextualTasksUiService* ui_service = GetUiService();
  if (!tab_list || !contextual_tasks_service_ || !ui_service ||
      !ShouldBeOpen()) {
    return false;
  }
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!active_tab || !active_tab->GetContents() || !task) {
    return false;
  }

  // A new thread can replace the current thread in place if no other tab in
  // this window shares the task.
  const SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  const std::set<SessionID> tab_ids = GetAllTabIdsInTabList(tab_list);
  const bool is_shared = std::ranges::any_of(
      contextual_tasks_service_->GetTabsAssociatedWithTask(task->GetTaskId()),
      [&](SessionID tab_id) {
        return tab_id != active_tab_id && tab_ids.contains(tab_id);
      });
  if (!is_shared) {
    return false;
  }

  const EntrySource entry_source = GetActiveEntrySource();
  const omnibox::ChromeAimEntryPoint entry_point =
      ui_service->GetInitialEntryPointForTask(task->GetTaskId());

  // Move only the active tab to a new task. Other tabs keep the current panel
  // `WebContents` and its thread.
  DisassociateTabFromTask(active_tab->GetContents());
  ContextualTask new_task = contextual_tasks_service_->CreateTask();
  ui_service->AssociateWebContentsToTask(active_tab->GetContents(),
                                         new_task.GetTaskId());
  MaybeCreateCachedWebContents(entry_point);
  auto it = task_id_to_web_contents_cache_.find(new_task.GetTaskId());
  if (it != task_id_to_web_contents_cache_.end()) {
    it->second->entry_source = entry_source;
    // The panel was already open, so don't record open latency or session
    // duration metrics for the new thread's `WebContents`.
    it->second->open_time_ticks = base::TimeTicks();
  }
  SetErrorPageVisible(false);
  UpdateWebContentsForActiveTab();
  UpdateContextualTaskUI();
  NotifyActiveTaskContextProvider();
  return true;
}

std::map<std::string, std::string>
ContextualTasksSidePanelCoordinator::GetTabRestoreData(
    tabs::TabInterface* tab) const {
  std::map<std::string, std::string> data;
  if (!ShouldRestoreSidePanelOnTabRestore() || !contextual_tasks_service_ ||
      !tab || !tab->GetContents() ||
      tabs_with_closed_panel_.contains(tab->GetHandle())) {
    return data;
  }
  std::optional<ContextualTask> task =
      contextual_tasks_service_->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(tab->GetContents()));
  if (!task) {
    return data;
  }
  const base::Uuid& task_id = task->GetTaskId();
  auto it = task_id_to_web_contents_cache_.find(task_id);
  const bool has_panel_contents = it != task_id_to_web_contents_cache_.end();
  // A reopened tab's panel isn't recreated until the tab becomes active, so it
  // is still pending if the tab is closed again before that.
  const bool is_panel_open =
      has_panel_contents ? it->second->is_open
                         : tasks_pending_panel_rebuild_.contains(task_id);
  if (!is_panel_open) {
    return data;
  }
  data[ContextualTasksTabRestoreData::kTaskIdKey] = task_id.AsLowercaseString();

  // Save the URL of the page that the panel shows, like an AI thread or a Lens
  // search, to load it again in the reopened tab's panel. The legacy panel
  // embeds the page. A panel that isn't recreated yet, or hasn't loaded its
  // page yet, uses the URL that it's recreated with.
  ContextualTasksUiService* ui_service = GetUiService();
  if (!ui_service) {
    return data;
  }
  GURL thread_url;
  if (!has_panel_contents) {
    thread_url = ui_service->GetCreationUrlForTask(task_id).value_or(GURL());
  } else {
    if (IsContextualTasksSidePanelRearchitectureEnabled()) {
      thread_url = it->second->web_contents->GetLastCommittedURL();
    } else if (ContextualTasksUIInterface* web_ui_interface =
                   GetWebUiInterface(it->second->web_contents.get())) {
      thread_url = web_ui_interface->GetInnerFrameUrl();
    }
    if (!ui_service->IsRestorableSidePanelUrl(thread_url)) {
      thread_url = it->second->restored_url;
    }
  }
  if (ui_service->IsRestorableSidePanelUrl(thread_url)) {
    data[ContextualTasksTabRestoreData::kThreadUrlKey] = thread_url.spec();
  }
  return data;
}

void ContextualTasksSidePanelCoordinator::ShareTabsWithNewThread(
    const std::vector<tabs::TabHandle>& tab_handles) {
  if (!browser_window_ || !CanShareTabContext(browser_window_->GetProfile())) {
    return;
  }

  std::vector<tabs::TabHandle> valid_tab_handles =
      FilterValidTabHandlesForSharing(tab_handles,
                                      browser_window_->GetProfile());
  if (valid_tab_handles.empty()) {
    return;
  }

  // If the side panel is already open in zero state on the active tab, attach
  // the selected tabs directly to the open task so sharing multiple tabs from
  // the tab strip stages them together without resetting previously staged
  // tabs.
  if (IsPanelOpenForContextualTask() && !IsShowingResults()) {
    if (std::optional<ContextualTask> current_task = GetCurrentTask()) {
      AttachTabsToTask(current_task->GetTaskId(), valid_tab_handles);
      return;
    }
  }

  std::vector<tabs::TabHandle> tabs_to_attach =
      BuildTabsToAttachWithActiveTab(browser_window_, valid_tab_handles);

  OpenInZeroState();

  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task.has_value()) {
    return;
  }
  AttachTabsToTask(task->GetTaskId(), tabs_to_attach);
  if (IsContextualTasksRearchitectureEnabled() ||
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (content::WebContents* panel_contents = GetActiveWebContents()) {
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          panel_contents)
          ->PreservePreStagedContext();
    }
  }
}

void ContextualTasksSidePanelCoordinator::ShareTabsWithExistingThread(
    const base::Uuid& task_id,
    const std::vector<tabs::TabHandle>& tab_handles,
    omnibox::ChromeAimEntryPoint entry_point) {
  if (!browser_window_ || !CanShareTabContext(browser_window_->GetProfile()) ||
      !task_id.is_valid()) {
    return;
  }
  if (const auto cache_it = task_id_to_web_contents_cache_.find(task_id);
      cache_it == task_id_to_web_contents_cache_.end() || !cache_it->second) {
    return;
  }

  std::vector<tabs::TabHandle> valid_tab_handles =
      FilterValidTabHandlesForSharing(tab_handles,
                                      browser_window_->GetProfile());
  if (valid_tab_handles.empty()) {
    return;
  }

  std::vector<tabs::TabHandle> tabs_to_attach =
      BuildTabsToAttachWithActiveTab(browser_window_, valid_tab_handles);

  std::optional<ContextualTask> current_task = GetCurrentTask();
  const bool switching_threads =
      !current_task.has_value() || current_task->GetTaskId() != task_id;
  if (switching_threads) {
    if (active_task_context_provider_) {
      active_task_context_provider_->ClearAllLocalTabUnderlines();
    }
    if (TabListInterface* tab_list = TabListInterface::From(browser_window_)) {
      if (tabs::TabInterface* active_tab = tab_list->GetActiveTab();
          active_tab && active_tab->GetContents()) {
        DisassociateTabFromTask(active_tab->GetContents());
        if (ContextualTasksUiService* ui_service = GetUiService()) {
          ui_service->AssociateWebContentsToTask(active_tab->GetContents(),
                                                 task_id);
        }
      }
    }
  }

  Show(/*transition_from_tab=*/false, entry_point);

  AttachTabsToTask(task_id, tabs_to_attach);
}

std::vector<ContextualTasksPanelController::RecentThreadInfo>
ContextualTasksSidePanelCoordinator::GetRecentThreads() const {
  constexpr size_t kMaxRecentThreads = 5;
  struct CandidateThread {
    base::Uuid task_id;
    std::u16string title;
    bool is_active;
    base::TimeTicks last_active_time_ticks;
  };
  std::vector<CandidateThread> candidates;
  content::WebContents* active_web_contents =
      IsPanelOpenForContextualTask() ? GetActiveWebContents() : nullptr;
  ContextualTasksUiService* ui_service = GetUiService();

  for (const auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (!cache_item || !cache_item->web_contents) {
      continue;
    }
    content::WebContents* wc = cache_item->web_contents.get();
    ContextualTasksUIInterface* web_ui_interface = GetWebUiInterface(wc);
    GURL url = web_ui_interface ? web_ui_interface->GetInnerFrameUrl() : GURL();
    if (url.is_empty()) {
      url = wc->GetLastCommittedURL();
    }
    if (url.is_empty() || url.IsAboutBlank() || !ui_service ||
        !ui_service->IsAiUrl(url) ||
        ContextualTasksUI::IsZeroState(url, ui_service)) {
      continue;
    }

    std::u16string title;
    std::string query_value;
    if (net::GetValueForKeyInQuery(url, "q", &query_value)) {
      title = std::u16string(
          base::TrimWhitespace(base::UTF8ToUTF16(query_value), base::TRIM_ALL));
    }
    if (title.empty() && contextual_tasks_service_) {
      for (SessionID tab_id :
           contextual_tasks_service_->GetTabsAssociatedWithTask(task_id)) {
        if (std::optional<ContextualTask> task =
                contextual_tasks_service_->GetContextualTaskForTab(tab_id)) {
          const std::optional<Thread> thread = task->GetThread();
          if (thread && !thread->title.empty()) {
            title = std::u16string(base::TrimWhitespace(
                base::UTF8ToUTF16(thread->title), base::TRIM_ALL));
          }
          if (title.empty() && !task->GetTitle().empty()) {
            title = std::u16string(base::TrimWhitespace(
                base::UTF8ToUTF16(task->GetTitle()), base::TRIM_ALL));
          }
          if (!title.empty()) {
            break;
          }
        }
      }
    }
    if (title.empty()) {
      continue;
    }

    candidates.push_back(CandidateThread{
        .task_id = task_id,
        .title = std::move(title),
        .is_active = (wc == active_web_contents),
        .last_active_time_ticks = cache_item->last_active_time_ticks,
    });
  }

  std::ranges::sort(
      candidates, [](const CandidateThread& a, const CandidateThread& b) {
        if (a.is_active != b.is_active) {
          return a.is_active > b.is_active;
        }
        if (a.last_active_time_ticks != b.last_active_time_ticks) {
          return a.last_active_time_ticks > b.last_active_time_ticks;
        }
        return a.task_id < b.task_id;
      });

  std::vector<RecentThreadInfo> result;
  const size_t count = std::min(candidates.size(), kMaxRecentThreads);
  result.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    result.push_back(RecentThreadInfo{
        .task_id = candidates[i].task_id,
        .title = std::move(candidates[i].title),
    });
  }
  return result;
}

void ContextualTasksSidePanelCoordinator::UnshareTabs(
    const std::vector<tabs::TabHandle>& tab_handles) {
  if (tab_handles.empty()) {
    return;
  }

  // 1. Collect all cached side-panel thread WebContents and include the active
  // panel WebContents if it is not already in the cache list.
  std::vector<content::WebContents*> target_web_contents =
      GetPanelWebContentsList();
  if (content::WebContents* active_contents = GetActiveWebContents();
      active_contents &&
      !std::ranges::contains(target_web_contents, active_contents)) {
    target_web_contents.push_back(active_contents);
  }

  // 2. Also include any open browser tabs hosting a full-tab AI Mode session
  // (including zero-state tabs that do not have a task ID yet).
  if (browser_window_) {
    if (auto* tab_list = TabListInterface::From(browser_window_)) {
      for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
        content::WebContents* tab_contents = tab ? tab->GetContents() : nullptr;
        auto* user_data =
            tab_contents ? ContextualTasksWebContentsUserData::FromWebContents(
                               tab_contents)
                         : nullptr;
        if (user_data &&
            (user_data->GetEffectiveTaskId().has_value() ||
             user_data->GetExistingContextualSessionHandle()) &&
            !std::ranges::contains(target_web_contents, tab_contents)) {
          target_web_contents.push_back(tab_contents);
        }
      }
    }
  }

  const bool is_rearchitecture_enabled =
      IsContextualTasksRearchitectureEnabled() ||
      IsContextualTasksSidePanelRearchitectureEnabled();

  // 3. For each unshared tab, remove its local underline and delete its tab
  // context from every collected thread WebContents.
  const Profile* const profile =
      browser_window_ ? browser_window_->GetProfile() : nullptr;
  if (!profile) {
    return;
  }
  for (tabs::TabHandle tab_handle : tab_handles) {
    tabs::TabInterface* const tab = tab_handle.Get();
    if (tab_handle == tabs::TabHandle::Null() ||
        (tab && tab->GetProfile() != profile)) {
      continue;
    }
    if (active_task_context_provider_) {
      active_task_context_provider_->RemoveLocalTabUnderline(
          tab_handle, /*source_web_contents=*/nullptr);
    }
    for (content::WebContents* web_contents : target_web_contents) {
      if (!web_contents) {
        continue;
      }
      if (active_task_context_provider_) {
        active_task_context_provider_->RemoveLocalTabUnderline(tab_handle,
                                                               web_contents);
      }
      if (is_rearchitecture_enabled) {
        ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
            web_contents)
            ->DeleteTabContext(tab_handle);
      }
    }
  }

  // 4. Refresh the active task context provider to update tab strip underlines.
  NotifyActiveTaskContextProvider();
}

bool ContextualTasksSidePanelCoordinator::IsPanelOpenForContextualTask() const {
  return contextual_tasks_panel_host_->IsPanelOpenForContextualTask();
}

bool ContextualTasksSidePanelCoordinator::IsShowingResults() const {
  return IsPanelOpenForContextualTask() && HasResults();
}

bool ContextualTasksSidePanelCoordinator::HasResults() const {
  return IsShowingLensResults() || IsShowingAimResults();
}

bool ContextualTasksSidePanelCoordinator::HasUnsubmittedInput() const {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return false;
  }

  auto cache_it = task_id_to_web_contents_cache_.find(task->GetTaskId());
  if (cache_it == task_id_to_web_contents_cache_.end() || !cache_it->second ||
      !cache_it->second->web_contents) {
    return false;
  }

  const auto* user_data = ContextualTasksWebContentsUserData::FromWebContents(
      cache_it->second->web_contents.get());
  return user_data && user_data->HasUnsubmittedQuery();
}

ContextualTasksPanelController::EntrySource
ContextualTasksSidePanelCoordinator::GetActiveEntrySource() const {
  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    for (const auto& it : task_id_to_web_contents_cache_) {
      if (it.second->web_contents.get() == active_web_contents) {
        return it.second->entry_source;
      }
    }
  }
  return ContextualTasksPanelController::EntrySource::kOther;
}

bool ContextualTasksSidePanelCoordinator::IsOnboardingTooltipVisible() const {
#if !BUILDFLAG(IS_ANDROID)
  return onboarding_controller_->IsBubbleShowing();
#else
  return false;
#endif
}

void ContextualTasksSidePanelCoordinator::TransferWebContentsFromTab(
    const base::Uuid& task_id,
    std::unique_ptr<content::WebContents> web_contents) {
  // Clear the back stack whenever a WebContents is moved to the panel. This
  // helps prevent any unintended back/forward navigation.
  if (web_contents->GetController().CanPruneAllButLastCommitted()) {
    web_contents->GetController().PruneAllButLastCommitted();
  }

  // If dev tools were open, close them. This prevents issues where the tab
  // backing the WebContents disappears and confuses the dev tools.
  // TODO(489511091): Ideally an event is triggered that allows dev tools to
  //                  react by popping the tools out into their own window.
  DevToolsUIBindings::Delegate* dev_tools_delegate =
      DevToolsWindow::GetInstanceForInspectedWebContents(web_contents.get());
  if (dev_tools_delegate) {
    dev_tools_delegate->CloseWindow();
  }

  SetBrowserWindowInterface(web_contents.get(), browser_window_);

  // Unlike `CreateWebContents()`, no `PermissionRequestManager` needs to be
  // created here: this `WebContents` comes from a tab, so it already has one
  // attached via `TabHelpers::AttachTabHelpers()`.

  // Register the transferred `WebContents` with the side panel's single
  // location bar.
  content::WebContents* transferred_web_contents = web_contents.get();
  if (permission_controller_) {
    permission_controller_->RegisterWebContents(transferred_web_contents);
  }
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    ContextualTasksPanelThreadObserver::CreateForWebContents(
        web_contents.get());
  }
  auto it = task_id_to_web_contents_cache_.find(task_id);
  // WebContents transferred from a tab has already completed its initial paint
  // as a tab. Do not attach an FCP observer and mark FCP as already recorded
  // to avoid skewing side panel opening latency metrics.
  if (it == task_id_to_web_contents_cache_.end()) {
    auto cache_item = std::make_unique<WebContentsCacheItem>(
        std::move(web_contents), /*is_open=*/true);
    cache_item->first_contentful_paint_recorded = true;
    task_id_to_web_contents_cache_[task_id] = std::move(cache_item);
  } else {
    MaybeDetachWebContents(it->second->web_contents.get());
    it->second->web_contents = std::move(web_contents);
    it->second->web_contents_observer =
        std::make_unique<SidePanelWebContentsObserver>(
            it->second->web_contents.get(), base::NullCallback(),
            base::NullCallback());
    it->second->first_contentful_paint_recorded = true;
    it->second->has_open_session = true;
    ResetSessionMetrics(*it->second);
  }
  UpdateOpenState(/*is_open=*/true);
  SetErrorPageVisible(false);
  UpdateWebContentsForActiveTab();
  // Fail closed when the transferred `WebContents` is not currently displayed
  // in an open side panel; callers that immediately open the panel activate it
  // via `Show()` / `OnSurfaceStateChanged(kVisible)`.
  if (permission_controller_ &&
      (GetActiveWebContents() != transferred_web_contents ||
       !IsPanelOpenForContextualTask())) {
    permission_controller_->DeactivateWebContents(transferred_web_contents);
  }
  UpdateContextualTaskUI();
}

void ContextualTasksSidePanelCoordinator::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  // Check if the navigation is a back/forward navigation with the resulting URL
  // being a contextual tasks URL. If the panel is open, this indicates that the
  // user is navigating back to the full tab contextual tasks page.
  if (navigation_handle->GetNavigationEntry() &&
      (navigation_handle->GetNavigationEntry()->GetTransitionType() &
       ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK) &&
      !navigation_handle->IsRendererInitiated() &&
      IsPanelOpenForContextualTask()) {
    if (auto* ui_service = GetUiService();
        ui_service->IsContextualTasksUrl(navigation_handle->GetURL())) {
      RecordUserActionAndHistogram(
          "ContextualTasks.BackButton.UserAction."
          "NavigatedFromSidePanelToFullTab");
    }
  }
}

void ContextualTasksSidePanelCoordinator::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  if (navigation_handle->HasUserGesture() &&
      ui::PageTransitionTypeIncludingQualifiersIs(
          navigation_handle->GetPageTransition(), ui::PAGE_TRANSITION_LINK)) {
    RecordUserActionAndHistogram(
        "ContextualTasks.ActiveTab.UserAction.LinkClicked");
  }

  // Same-document navigations change the URL without triggering
  // `PrimaryPageChanged()`, and may not change the title either.
  if (navigation_handle->IsSameDocument()) {
    UpdateContextualTaskUI();
  }
}

void ContextualTasksSidePanelCoordinator::PrimaryPageChanged(
    content::Page& page) {
  if (GetIsProtectedPageErrorEnabled()) {
    SetErrorPageVisible(false);
  }

  // Hide panel if contextual tasks pages is loaded on tab.
  GURL url = page.GetMainDocument().GetLastCommittedURL();
  if (auto* ui_service = GetUiService();
      ui_service->IsContextualTasksUrl(url) &&
      !suppress_hide_on_contextual_tasks_url_for_testing_) {
    UpdateOpenState(/*is_open=*/false);
    Hide();
  }

  UpdateContextualTaskUI();
}

void ContextualTasksSidePanelCoordinator::TitleWasSet(
    content::NavigationEntry* entry) {
  UpdateContextualTaskUI();
}

content::WebContents*
ContextualTasksSidePanelCoordinator::GetActiveWebContents() const {
  return contextual_tasks_panel_host_->GetWebContents();
}

content::WebContents*
ContextualTasksSidePanelCoordinator::GetToolbarWebContents() const {
  return contextual_tasks_panel_host_->GetToolbarWebContents();
}

std::unique_ptr<content::WebContents>
ContextualTasksSidePanelCoordinator::DetachWebContentsForTask(
    const base::Uuid& task_id) {
  auto it = task_id_to_web_contents_cache_.find(task_id);
  if (it != task_id_to_web_contents_cache_.end()) {
    std::unique_ptr<content::WebContents> web_contents =
        std::move(it->second->web_contents);
    // Unregister before detaching so `MaybeDetachWebContents()` clears the
    // panel host without deactivating a `WebContents` moving to a tab.
    if (permission_controller_) {
      permission_controller_->UnregisterWebContents(web_contents.get());
    }
    MaybeDetachWebContents(web_contents.get());
    MaybeRemoveImplicitTabContext(web_contents.get());
    // The tab's `ContextualTasksTabNavigationObserver` takes over syncing its
    // task with its AI Mode thread.
    web_contents->RemoveUserData(
        ContextualTasksPanelThreadObserver::UserDataKey());
    // Reset the association with the BrowserWindow since the WebContents will
    // soon be associated with a tab.
    webui::SetBrowserWindowInterface(web_contents.get(),
                                     /*browser_window_interface=*/nullptr);
#if BUILDFLAG(ENABLE_EXTENSIONS)
    // Set ViewType to kTabContents so `ChromeSpeechRecognitionManagerDelegate`
    // allows speech recognition in `CheckRenderFrameType()`.
    extensions::SetViewType(web_contents.get(),
                            extensions::mojom::ViewType::kTabContents);
#endif
    // Clear the WebContents delegate since `ContextualTasksWebView` will no
    // longer be a valid delegate when WebContents is moved to a tab.
    web_contents->SetDelegate(nullptr);
    RecordCacheItemSessionEndMetrics(*it->second);
    task_id_to_web_contents_cache_.erase(it);
    return web_contents;
  }

  return nullptr;
}

void ContextualTasksSidePanelCoordinator::OnTaskChanged(
    content::WebContents* web_contents,
    base::Uuid new_task_id) {
  content::WebContents* target_web_contents = web_contents;
  // Post-rearchitecture, the panel's AI Mode `WebContents` itself may report
  // the change (see `ContextualTasksPanelThreadObserver`), and it may not be
  // the active one. Otherwise, update the active panel `WebContents`.
  if (IsContextualTasksSidePanelRearchitectureEnabled() &&
      (!web_contents || !GetWebContentsCacheItemForWebContents(web_contents))) {
    target_web_contents = GetActiveWebContents();
  }

  std::unique_ptr<WebContentsCacheItem> cache_item;
  std::optional<base::Uuid> old_task_id;
  // Find the web_contents from cache.
  for (auto it = task_id_to_web_contents_cache_.begin();
       it != task_id_to_web_contents_cache_.end(); ++it) {
    if (it->second->web_contents.get() == target_web_contents) {
      old_task_id = it->first;
      cache_item = std::move(it->second);
      task_id_to_web_contents_cache_.erase(it);
      break;
    }
  }

  if (cache_item) {
    // The new task takes over the WebContents, so it doesn't need a rebuild.
    tasks_pending_panel_rebuild_.erase(new_task_id);
    const EntrySource old_entry_source = cache_item->entry_source;
    const size_t old_link_click_count = cache_item->link_click_count;
    const base::TimeTicks old_last_link_click_time_ticks =
        cache_item->last_link_click_time_ticks;
    const size_t old_query_submit_count = cache_item->query_submit_count;
    const bool was_open = cache_item->is_open;
    const bool split_from_old_task =
        ShouldScopeSidePanelStateToTab() && old_task_id &&
        *old_task_id != new_task_id && was_open &&
        IsTaskAssociatedWithTabInWindow(*old_task_id);

    // If found, update the found WebContents with new_task_id.
    // This will potentially kick out the existing WebContents with new_task_id
    // since only 1 WebContents per task is kept in the cache.
    size_t existing_new_task_link_clicks = 0;
    base::TimeTicks existing_new_task_last_link_click_time_ticks;
    size_t existing_new_task_query_submits = 0;
    auto it = task_id_to_web_contents_cache_.find(new_task_id);
    if (it != task_id_to_web_contents_cache_.end()) {
      existing_new_task_link_clicks = it->second->link_click_count;
      existing_new_task_last_link_click_time_ticks =
          it->second->last_link_click_time_ticks;
      existing_new_task_query_submits = it->second->query_submit_count;
      MaybeDetachWebContents(it->second->web_contents.get());
    }
    if (split_from_old_task) {
      cache_item->link_click_count = existing_new_task_link_clicks;
      cache_item->last_link_click_time_ticks =
          existing_new_task_last_link_click_time_ticks;
      cache_item->query_submit_count = existing_new_task_query_submits;
    }
    task_id_to_web_contents_cache_[new_task_id] = std::move(cache_item);

    // When the thread change is scoped to the tab, tabs that are still
    // associated with the old task keep its thread. Recreate its WebContents
    // right away if one of those tabs shows the panel, so that the thread is
    // ready when the tab becomes active. Otherwise, recreate it when the panel
    // is reopened on one of them.
    if (split_from_old_task) {
      tasks_pending_panel_rebuild_[*old_task_id] = old_entry_source;
      if (IsPanelOpenOnTabOfTask(*old_task_id)) {
        RebuildCachedWebContentsForTask(*old_task_id);
        if (auto old_it = task_id_to_web_contents_cache_.find(*old_task_id);
            old_it != task_id_to_web_contents_cache_.end() && old_it->second) {
          old_it->second->link_click_count = old_link_click_count;
          old_it->second->last_link_click_time_ticks =
              old_last_link_click_time_ticks;
          old_it->second->query_submit_count = old_query_submit_count;
        }
      }
    }
  }

  // Since the task has just changed, ensure that
  // ContextualSearchWebContentsHelper is updated with the task ID and session
  // handle. Note that it ContextualSearchWebContentsHelper can be from an
  // existing WebContents or a newly created one.
  UpdateContextualSearchWebContentsHelperForTask(
      contextual_search_service_, browser_window_, contextual_tasks_service_,
      this, target_web_contents, new_task_id);
}

void ContextualTasksSidePanelCoordinator::OnAiInteraction() {
  in_cobrowsing_session_ = true;
}

void ContextualTasksSidePanelCoordinator::OnLinkClicked() {
  OnAiInteraction();
  content::WebContents* web_contents = GetActiveWebContents();
  if (!web_contents) {
    web_contents = GetPanelWebContentsForActiveTab();
  }
  if (WebContentsCacheItem* cache_item =
          GetWebContentsCacheItemForWebContents(web_contents)) {
    cache_item->link_click_count++;
    cache_item->last_link_click_time_ticks = base::TimeTicks::Now();
  }
}

void ContextualTasksSidePanelCoordinator::OnQuerySubmitted() {
  content::WebContents* web_contents = GetActiveWebContents();
  if (!web_contents) {
    web_contents = GetPanelWebContentsForActiveTab();
  }
  WebContentsCacheItem* cache_item =
      GetWebContentsCacheItemForWebContents(web_contents);
  if (!cache_item || !cache_item->has_open_session) {
    return;
  }
  cache_item->query_submit_count++;
  if (cache_item->entry_source == EntrySource::kAbaOnRamp) {
    base::RecordAction(base::UserMetricsAction(
        "ContextualTasks.SearchJourney.QuerySubmitted"));
  }
}

void ContextualTasksSidePanelCoordinator::SetPendingTaskForTab(
    tabs::TabInterface* tab,
    const base::Uuid& task_id) {
  if (tab && tab->GetContents()) {
    ContextualTasksWebContentsUserData::CreateForWebContents(
        tab->GetContents());
    auto* user_data =
        ContextualTasksWebContentsUserData::FromWebContents(tab->GetContents());
    if (user_data) {
      user_data->set_pending_task_id(task_id);
    }
  }
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksSidePanelCoordinator::
    GetContextualSearchSessionHandleForPanel() {
  auto* web_contents = GetActiveWebContents();
  if (!web_contents) {
    return nullptr;
  }
  if (auto* helper =
          ContextualSearchWebContentsHelper::FromWebContents(web_contents)) {
    if (helper->session_handle()) {
      return helper->session_handle();
    }
  }
  auto* web_ui_interface = GetWebUiInterface(web_contents);
  return web_ui_interface
             ? web_ui_interface->GetOrCreateContextualSessionHandle()
             : nullptr;
}

std::vector<content::WebContents*>
ContextualTasksSidePanelCoordinator::GetPanelWebContentsList() const {
  std::vector<content::WebContents*> result;
  for (const auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    result.push_back(cache_item->web_contents.get());
  }
  return result;
}

ContextualTasksSidePanelCoordinator::WebContentsCacheItem*
ContextualTasksSidePanelCoordinator::GetWebContentsCacheItemForWebContents(
    content::WebContents* web_contents) {
  for (auto& it : task_id_to_web_contents_cache_) {
    if (it.second->web_contents.get() == web_contents) {
      return it.second.get();
    }
  }
  return nullptr;
}

void ContextualTasksSidePanelCoordinator::OnTabAdded(TabListInterface& tab_list,
                                                     tabs::TabInterface* tab,
                                                     int index) {
  MaybeRestorePanelForTab(tab);

  // Do not inherit task association from the opener tab if the side panel is
  // not open (e.g. when the panel was closed and only the ephemeral button
  // remains, or when viewing a full-tab Contextual Tasks page).
  if (!IsPanelOpenForContextualTask()) {
    return;
  }

  // A tab opened by the panel's own UI isn't a link opened from the opener
  // tab's page, even though the tab strip makes the active tab its opener.
  if (is_opening_tab_from_panel_ui_) {
    return;
  }

  content::WebContents* content = tab->GetContents();

  // If the new tab is already associated with a task, do nothing.
  if (contextual_tasks_service_->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(content))) {
    return;
  }

  // If the new tab has an opener and it's associated to a task, associate
  // the new tab to the same task.
  tabs::TabInterface* opener = tab_list.GetOpenerForTab(tab->GetHandle());
  if (!opener) {
    return;
  }
  // Check if the new tab is opened through a link click
  content::NavigationController& controller = content->GetController();
  if (!controller.GetActiveEntry() ||
      !ui::PageTransitionCoreTypeIs(
          controller.GetActiveEntry()->GetTransitionType(),
          ui::PAGE_TRANSITION_LINK)) {
    return;
  }
  std::optional<ContextualTask> task =
      contextual_tasks_service_->GetContextualTaskForTab(
          sessions::SessionTabHelper::IdForTab(opener->GetContents()));
  if (task) {
    if (auto* ui_service = GetUiService()) {
      ui_service->AssociateWebContentsToTask(content, task->GetTaskId());
    }
  }
}

void ContextualTasksSidePanelCoordinator::OnTabRemoved(
    TabListInterface& tab_list,
    tabs::TabInterface* tab,
    TabRemovedReason removed_reason) {
  // Do not disassociate the tab from the task if inserted into panel or another
  // tab strip.
  if (removed_reason != TabRemovedReason::kInsertedIntoSidePanel &&
      removed_reason != TabRemovedReason::kInsertedIntoOtherTabStrip) {
    // Check if the side panel was open for the tab that is being removed. Only
    // record the user action and histogram if so.
    content::WebContents* web_contents = tab->GetContents();
    if (web_contents) {
      SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents);
      std::optional<ContextualTask> task =
          contextual_tasks_service_
              ? contextual_tasks_service_->GetContextualTaskForTab(tab_id)
              : std::nullopt;
      if (task) {
        auto it = task_id_to_web_contents_cache_.find(task->GetTaskId());
        if (it != task_id_to_web_contents_cache_.end()) {
          WebContentsCacheItem* cache_item = it->second.get();
          if (cache_item && cache_item->is_open &&
              !tabs_with_closed_panel_.contains(tab->GetHandle())) {
            bool is_active_tab = false;
            content::WebContents* cached_web_contents =
                cache_item->web_contents.get();
            if (cached_web_contents &&
                cached_web_contents == GetActiveWebContents()) {
              is_active_tab = true;
            }
            ContextualTasksTabCloseState close_state =
                is_active_tab ? ContextualTasksTabCloseState::kActiveTab
                              : ContextualTasksTabCloseState::kBackgroundTab;
            base::UmaHistogramEnumeration(
                "ContextualTasks.Tab.ClosedWithSidePanelOpenState",
                close_state);
            base::UmaHistogramEnumeration(
                cache_item->link_click_count > 0
                    ? "ContextualTasks.Tab.ClosedWithSidePanelOpenState."
                      "WithLinkClick"
                    : "ContextualTasks.Tab.ClosedWithSidePanelOpenState."
                      "WithoutLinkClick",
                close_state);
            if (is_active_tab) {
              base::RecordAction(
                  base::UserMetricsAction("ContextualTasks.Tab.UserAction."
                                          "ClosedActiveTabWithSidePanelOpen"));
            } else {
              base::RecordAction(base::UserMetricsAction(
                  "ContextualTasks.Tab.UserAction."
                  "ClosedBackgroundTabWithSidePanelOpen"));
            }
          }
        }
      }
    }
    DisassociateTabFromTask(tab->GetContents());
  }
  tabs_with_closed_panel_.erase(tab->GetHandle());
}

void ContextualTasksSidePanelCoordinator::OnThemeChanged() {
  MaybeRefreshWebContentsForDarkModeChange();
}

void ContextualTasksSidePanelCoordinator::OnNativeThemeUpdated(
    ui::NativeTheme* observed_theme) {
  MaybeRefreshWebContentsForDarkModeChange();
}

void ContextualTasksSidePanelCoordinator::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  if (!accounts_in_cookie_jar_info.AreAccountsFresh()) {
    return;
  }
  const bool was_signed_in_to_web = is_signed_in_to_web_;
  is_signed_in_to_web_ =
      !accounts_in_cookie_jar_info.GetPotentiallyInvalidSignedInAccounts()
           .empty();
  if (was_signed_in_to_web && !is_signed_in_to_web_) {
#if !BUILDFLAG(IS_ANDROID)
    // Do not auto-refresh the side panel when the user deletes sign-in cookies
    // directly from the side panel's "On-device site data" dialog; instead,
    // let the dialog show the standard reload infobar prompt when closed.
    auto has_site_data_dialog_or_reload_prompt = [](content::WebContents* wc) {
      if (!wc) {
        return false;
      }
      if (PageSpecificSiteDataDialogController::FromWebContents(wc)) {
        return true;
      }
      if (auto* infobar_manager =
              infobars::ContentInfoBarManager::FromWebContents(wc)) {
        return std::ranges::any_of(
            infobar_manager->infobars(), [](const infobars::InfoBar* infobar) {
              return infobar->GetIdentifier() ==
                     infobars::InfoBarDelegate::
                         COLLECTED_COOKIES_INFOBAR_DELEGATE;
            });
      }
      return false;
    };
    if (has_site_data_dialog_or_reload_prompt(GetActiveWebContents()) ||
        std::ranges::any_of(GetPanelWebContentsList(),
                            has_site_data_dialog_or_reload_prompt)) {
      return;
    }
#endif
    ResetWebContentsToZeroStateAfterWebSignOut();
  }
}

void ContextualTasksSidePanelCoordinator::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

void ContextualTasksSidePanelCoordinator::OnCookieChange(
    const net::CookieChangeInfo& change) {
  if (GaiaConstants::kGaiaSigninCookieName != change.cookie.Name() &&
      change.cause != net::CookieChangeCause::EXPLICIT) {
    return;
  }
  CheckOffTheRecordSigninCookie();
}

void ContextualTasksSidePanelCoordinator::
    ResetWebContentsToZeroStateAfterWebSignOut() {
  if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
    ResetLegacyWebContentsToZeroStateAfterWebSignOut();
    return;
  }
  ContextualTasksUiService* ui_service = GetUiService();
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  if (!ui_service || !contextual_tasks_service_ || !tab_list) {
    return;
  }

  const std::set<SessionID> window_tab_ids = GetAllTabIdsInTabList(tab_list);
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  const SessionID active_tab_id =
      active_tab && active_tab->GetContents()
          ? sessions::SessionTabHelper::IdForTab(active_tab->GetContents())
          : SessionID::InvalidValue();

  // Move any panels pending a rebuild (e.g. from a reopened tab) to a new
  // zero-state task so that activating the tab does not load the signed-out
  // account's thread.
  for (const auto& [old_task_id, entry_source] :
       std::exchange(tasks_pending_panel_rebuild_, {})) {
    if (task_id_to_web_contents_cache_.contains(old_task_id)) {
      continue;
    }
    std::vector<SessionID> tabs_in_window;
    for (SessionID tab_id :
         contextual_tasks_service_->GetTabsAssociatedWithTask(old_task_id)) {
      if (window_tab_ids.contains(tab_id)) {
        tabs_in_window.push_back(tab_id);
      }
    }
    if (tabs_in_window.empty()) {
      continue;
    }
    const base::Uuid new_task_id =
        contextual_tasks_service_->CreateTask().GetTaskId();
    for (SessionID tab_id : tabs_in_window) {
      contextual_tasks_service_->AssociateTabWithTask(new_task_id, tab_id);
    }
    ui_service->SetInitialUrlForTask(
        new_task_id, ui_service->GetDefaultAiPageUrlForTask(new_task_id));
    tasks_pending_panel_rebuild_[new_task_id] = entry_source;
  }

  // Collect weak pointers first, as moving a panel to a new task re-keys the
  // cache.
  struct CachedPanelToReset {
    base::Uuid task_id;
    base::WeakPtr<content::WebContents> web_contents;
  };
  std::vector<CachedPanelToReset> panels_to_reset;
  panels_to_reset.reserve(task_id_to_web_contents_cache_.size());
  for (auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (cache_item && cache_item->web_contents) {
      panels_to_reset.push_back(
          {task_id, cache_item->web_contents->GetWeakPtr()});
    }
  }

  for (const CachedPanelToReset& panel : panels_to_reset) {
    if (!panel.web_contents) {
      continue;
    }
    // Move the panel to a new task so that its signed-out account's thread
    // stays with the previous task and isn't restored in the panel.
    auto* thread_observer = ContextualTasksPanelThreadObserver::FromWebContents(
        panel.web_contents.get());
    if (!thread_observer) {
      continue;
    }

    // When side panel state is scoped to the tab, `OnTaskChanged` only moves
    // the active tab to the new task and rebuilds `panel.task_id` for any other
    // tabs in this window still associated with it. Temporarily disassociate
    // those background tabs so that they move to the new zero-state task too
    // instead of rebuilding the signed-out thread.
    std::vector<SessionID> shared_background_tabs;
    if (ShouldScopeSidePanelStateToTab() && active_tab_id.is_valid()) {
      const std::vector<SessionID> associated_tabs =
          contextual_tasks_service_->GetTabsAssociatedWithTask(panel.task_id);
      if (std::ranges::contains(associated_tabs, active_tab_id)) {
        for (SessionID tab_id : associated_tabs) {
          if (tab_id != active_tab_id && window_tab_ids.contains(tab_id)) {
            shared_background_tabs.push_back(tab_id);
            contextual_tasks_service_->DisassociateTabFromTask(panel.task_id,
                                                               tab_id);
          }
        }
      }
    }

    std::optional<base::Uuid> new_task_id = thread_observer->MoveToNewTask();
    for (SessionID tab_id : shared_background_tabs) {
      contextual_tasks_service_->AssociateTabWithTask(
          new_task_id.value_or(panel.task_id), tab_id);
    }
    if (!new_task_id || !panel.web_contents) {
      continue;
    }
    if (auto it = task_id_to_web_contents_cache_.find(*new_task_id);
        it != task_id_to_web_contents_cache_.end() && it->second) {
      it->second->restored_url = GURL();
    }
    const GURL url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
        ui_service->GetDefaultAiPageUrlForTask(*new_task_id),
        panel.web_contents.get());
    panel.web_contents->GetController().LoadURL(
        url, content::Referrer(), ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
        std::string());
  }
}

void ContextualTasksSidePanelCoordinator::
    ResetLegacyWebContentsToZeroStateAfterWebSignOut() {
  ContextualTasksUiService* ui_service = GetUiService();
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  if (!ui_service || !contextual_tasks_service_ || !tab_list) {
    return;
  }
  const std::set<SessionID> window_tab_ids = GetAllTabIdsInTabList(tab_list);

  // Collect every task with an open panel in this window, whether cached or
  // pending a rebuild, along with the entry source to carry over to its
  // replacement. Tabs of a task whose panel is closed (e.g. preserved by
  // `ShouldPreserveTaskOnClose()`) are disassociated from it instead, so that
  // reopening the panel starts a fresh zero-state task rather than queueing a
  // rebuild that could reopen the closed panel on tab switch.
  std::map<base::Uuid, EntrySource> tasks_to_reset =
      std::exchange(tasks_pending_panel_rebuild_, {});
  std::vector<base::Uuid> closed_tasks;
  for (const auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (!cache_item) {
      continue;
    }
    if (cache_item->is_open) {
      tasks_to_reset.emplace(task_id, cache_item->entry_source);
    } else {
      closed_tasks.push_back(task_id);
    }
  }
  for (const base::Uuid& task_id : closed_tasks) {
    for (SessionID tab_id :
         contextual_tasks_service_->GetTabsAssociatedWithTask(task_id)) {
      if (window_tab_ids.contains(tab_id)) {
        contextual_tasks_service_->DisassociateTabFromTask(task_id, tab_id);
      }
    }
  }

  // Discard the stale signed-in `WebContents`. Pre-rearchitecture panels load
  // the thread inside the chrome://contextual-tasks WebUI, so there is no
  // `ContextualTasksPanelThreadObserver` to move it to a new task in place.
  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    MaybeDetachWebContents(active_web_contents);
  }
  for (const auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (cache_item) {
      RecordCacheItemSessionEndMetrics(*cache_item);
    }
  }
  task_id_to_web_contents_cache_.clear();

  // Move this window's tabs to new zero-state tasks, pending a panel rebuild,
  // so that activating them (or the active tab below) loads a signed-out zero
  // state instead of the signed-out account's thread.
  for (const auto& [old_task_id, entry_source] : tasks_to_reset) {
    std::vector<SessionID> tabs_in_window;
    for (SessionID tab_id :
         contextual_tasks_service_->GetTabsAssociatedWithTask(old_task_id)) {
      if (window_tab_ids.contains(tab_id)) {
        tabs_in_window.push_back(tab_id);
      }
    }
    if (tabs_in_window.empty()) {
      continue;
    }
    const base::Uuid new_task_id =
        contextual_tasks_service_->CreateTask().GetTaskId();
    for (SessionID tab_id : tabs_in_window) {
      contextual_tasks_service_->AssociateTabWithTask(new_task_id, tab_id);
    }
    // Carry over the entry point so the zero-state URL keeps its AIM entry
    // point params.
    ui_service->SetInitialEntryPointForTask(
        new_task_id, ui_service->GetInitialEntryPointForTask(old_task_id));
    tasks_pending_panel_rebuild_[new_task_id] = entry_source;
  }

  if (active_task_context_provider_) {
    active_task_context_provider_->ClearAllLocalTabUnderlines();
  }

  // The WebUI's <webview> loads the thread in the isolated
  // `persist:contextual-tasks` storage partition, which a web sign-out does
  // not clear. Drop the signed-out account's cookies from it before any panel
  // is rebuilt, so the zero state does not come back signed in. Rebuilds of
  // pending tasks are held back until the cookies are cleared.
  ++webview_cookie_clears_in_flight_;
  ui_service->ClearWebviewPartitionCookies(
      base::BindOnce(&ContextualTasksSidePanelCoordinator::
                         OnWebviewPartitionCookiesClearedAfterWebSignOut,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ContextualTasksSidePanelCoordinator::
    OnWebviewPartitionCookiesClearedAfterWebSignOut() {
  CHECK_GT(webview_cookie_clears_in_flight_, 0);
  if (--webview_cookie_clears_in_flight_ > 0) {
    // Another sign-out started clearing in the meantime; wait for it.
    return;
  }
  // Rebuild the active tab's new task in zero state now that the signed-out
  // account's cookies are gone, whether the panel stayed open (or was reopened
  // via `Show()`) while clearing, or the user switched to a tab whose pending
  // rebuild was held back. The task's entry point was already copied over.
  const bool was_panel_open = IsPanelOpenForContextualTask();
  if (was_panel_open) {
    MaybeCreateCachedWebContents(
        omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);
  } else {
    MaybeRebuildPanelForActiveTab(
        TabListInterface::From(browser_window_)->GetActiveTab());
  }
  UpdateWebContentsForActiveTab();
  // Opens the panel, and updates its UI, if a held-back rebuild made it open.
  UpdatePanelVisibility();
  if (was_panel_open) {
    UpdateContextualTaskUI();
  }
  NotifyActiveTaskContextProvider();
}

void ContextualTasksSidePanelCoordinator::CheckOffTheRecordSigninCookie() {
  Profile* profile = browser_window_ ? browser_window_->GetProfile() : nullptr;
  if (!profile || !profile->GetDefaultStoragePartition()) {
    return;
  }
  network::mojom::CookieManager* cookie_manager =
      profile->GetDefaultStoragePartition()
          ->GetCookieManagerForBrowserProcess();
  if (!cookie_manager) {
    return;
  }
  cookie_manager->GetCookieList(
      GaiaUrls::GetInstance()->secure_google_url(),
      net::CookieOptions::MakeAllInclusive(),
      net::CookiePartitionKeyCollection(),
      base::BindOnce(
          &ContextualTasksSidePanelCoordinator::OnOffTheRecordCookiesRead,
          weak_ptr_factory_.GetWeakPtr()));
}

void ContextualTasksSidePanelCoordinator::OnOffTheRecordCookiesRead(
    const net::CookieAccessResultList& cookies,
    const net::CookieAccessResultList& /*excluded_cookies*/) {
  const bool was_signed_in_to_web = is_signed_in_to_web_;
  is_signed_in_to_web_ = std::ranges::any_of(
      cookies, [](const net::CookieWithAccessResult& cookie_with_result) {
        return cookie_with_result.cookie.Name() ==
               GaiaConstants::kGaiaSigninCookieName;
      });
  if (was_signed_in_to_web && !is_signed_in_to_web_) {
    ResetWebContentsToZeroStateAfterWebSignOut();
  }
}

std::optional<ContextualTask>
ContextualTasksSidePanelCoordinator::GetCurrentTask() {
  tabs::TabInterface* active_tab_interface =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (!active_tab_interface) {
    return std::nullopt;
  }

  if (active_tab_interface->GetContents()) {
    auto* user_data = ContextualTasksWebContentsUserData::FromWebContents(
        active_tab_interface->GetContents());
    if (user_data && user_data->pending_task_id().has_value()) {
      base::Uuid task_id = *user_data->pending_task_id();
      SessionID session_id = sessions::SessionTabHelper::IdForTab(
          active_tab_interface->GetContents());
      if (session_id.is_valid()) {
        if (auto* ui_service = GetUiService()) {
          ui_service->AssociateWebContentsToTask(
              active_tab_interface->GetContents(), task_id);
          user_data->set_pending_task_id(std::nullopt);
        }
      }
      return ContextualTask(task_id, /*is_ephemeral=*/true);
    }
  }

  return contextual_tasks_service_->GetContextualTaskForTab(
      sessions::SessionTabHelper::IdForTab(
          active_tab_interface->GetContents()));
}

std::optional<ContextualTask>
ContextualTasksSidePanelCoordinator::GetCurrentTask() const {
  tabs::TabInterface* active_tab_interface =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (!active_tab_interface) {
    return std::nullopt;
  }

  if (active_tab_interface->GetContents()) {
    const auto* user_data = ContextualTasksWebContentsUserData::FromWebContents(
        active_tab_interface->GetContents());
    if (user_data && user_data->pending_task_id().has_value()) {
      return ContextualTask(*user_data->pending_task_id(),
                            /*is_ephemeral=*/true);
    }
  }

  return contextual_tasks_service_->GetContextualTaskForTab(
      sessions::SessionTabHelper::IdForTab(
          active_tab_interface->GetContents()));
}

bool ContextualTasksSidePanelCoordinator::IsPendingErrorPageTask(
    const ContextualTask* task) const {
  if (!task || task_id_to_web_contents_cache_.contains(task->GetTaskId())) {
    return false;
  }
  ContextualTasksUiService* ui_service = GetUiService();
  return ui_service &&
         !ui_service->GetCreationUrlForTask(task->GetTaskId()).has_value() &&
         !ui_service->IsTaskWaitingForUrl(task->GetTaskId()) &&
         ui_service->IsPendingErrorPage(task->GetTaskId());
}

void ContextualTasksSidePanelCoordinator::UpdatePanelVisibility() {
  bool should_be_open = ShouldBeOpen();

  // If state is open and the panel is closed, open the panel.
  if (should_be_open && !IsPanelOpenForContextualTask()) {
    Unhide();
    return;
  }

  // If state is closed and the panel is open, close the panel.
  if (!should_be_open && IsPanelOpenForContextualTask()) {
    Hide();
    return;
  }
}

void ContextualTasksSidePanelCoordinator::CleanUpUnusedWebContents() {
  std::set<SessionID> tab_ids =
      GetAllTabIdsInTabList(TabListInterface::From(browser_window_));
  for (auto it = task_id_to_web_contents_cache_.begin();
       it != task_id_to_web_contents_cache_.end();) {
    base::Uuid task_id = it->first;
    content::WebContents* web_contents = it->second->web_contents.get();

    bool associated_with_tab = false;
    for (auto tab_id :
         contextual_tasks_service_->GetTabsAssociatedWithTask(task_id)) {
      if (tab_ids.contains(tab_id)) {
        associated_with_tab = true;
        break;
      }
    }

    bool is_active = GetActiveWebContents() == web_contents;
    bool expired =
        base::TimeTicks::Now() - it->second->last_active_time_ticks >
        base::Minutes(ContextualTasksInactiveSidePanelKeepInCacheMinutes());

    // If the WebContents has no open tabs associated with it in the current
    // window, or is not active for long enough time, then remove it.
    if (!associated_with_tab || (!is_active && expired)) {
      RecordCacheItemSessionEndMetrics(*it->second);
      MaybeDetachWebContents(web_contents);
      it = task_id_to_web_contents_cache_.erase(it);
    } else {
      ++it;
    }
  }

  // Drop pending rebuilds for tasks that are no longer associated with any tab
  // in this window.
  std::erase_if(tasks_pending_panel_rebuild_, [&](const auto& entry) {
    return std::ranges::none_of(
        contextual_tasks_service_->GetTabsAssociatedWithTask(entry.first),
        [&](SessionID tab_id) { return tab_ids.contains(tab_id); });
  });
}

bool ContextualTasksSidePanelCoordinator::UpdateWebContentsForActiveTab() {
  // Return "can't update" result, e.g. if view has not been initialized yet.
  if (!contextual_tasks_panel_host_->IsPanelInitialized()) {
    return false;
  }

  content::WebContents* prev_web_contents = GetActiveWebContents();
  if (prev_web_contents) {
    auto* cache_item = GetWebContentsCacheItemForWebContents(prev_web_contents);
    if (cache_item) {
      cache_item->last_active_time_ticks = base::TimeTicks::Now();
    }
  }

  content::WebContents* web_contents = GetPanelWebContentsForActiveTab();

  bool contents_changed = prev_web_contents != web_contents;
  if (contents_changed) {
    // The toolbar UI itself and location bar class are shared across tasks.
    // Update the single location bar and permission controller to point to
    // `web_contents` (OR clear the toolbar if `web_contents` is null) and push
    // the updated state to the WebUI. This must run before `SetWebContents()`
    // to have the correct web contents, as `SetWebContents()`
    // synchronously marks `web_contents` visible and may trigger
    // `PermissionRequestManager` to query `location_bar_->GetWebContents()`.
    const bool is_active = IsPanelOpenForContextualTask() && ShouldBeOpen();
    if (permission_controller_) {
      permission_controller_->Update(web_contents);
      // Require both host-open and per-tab `ShouldBeOpen()` so switching to a
      // closed preserved tab does not transiently activate its `WebContents`
      // before `Hide()` runs.
      permission_controller_->SetActiveWebContents(is_active ? web_contents
                                                             : nullptr);
    }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
    if (extensions_container_) {
      extensions_container_->SetWebContents(web_contents);
    }
#endif
    auto* next_cache_item = GetWebContentsCacheItemForWebContents(web_contents);
    if (next_cache_item) {
      next_cache_item->last_active_time_ticks = base::TimeTicks::Now();
    }
    contextual_tasks_panel_host_->SetWebContents(web_contents);
    // The panel now shows a different task, which may have been opened from a
    // different entry point, and the host doesn't report `kClosed`/`kVisible`
    // when the task is swapped in a visible panel. End the visible segment of
    // the previous task and, if the panel stays visible, start one for the new
    // task.
    RecordShownDurationSegment();
    if (is_active) {
      StartShownDurationSegment();
    }
    // Re-apply inactive state after `SetWebContents()` because attaching a
    // `WebContents` to Android `ThinWebView` invokes `AttachTabHelpers()` and
    // re-enables permission requests.
    if (permission_controller_ && web_contents && !is_active) {
      permission_controller_->DeactivateWebContents(web_contents);
    }
    if (prev_web_contents) {
      MaybeRemoveImplicitTabContext(prev_web_contents);
    }
#if !BUILDFLAG(IS_ANDROID)
    onboarding_controller_->CloseBubble();
    if (next_cache_item) {
      onboarding_controller_->SetEntryPoint(next_cache_item->entry_point);
    }
#endif
    NotifyExpandToFullTabStateChanged();
    // The panel swapped tasks in place, so the results page changed too.
    NotifyResultsPageChanged();
  }

  return contents_changed;
}

void ContextualTasksSidePanelCoordinator::OnActiveTabChanged(
    TabListInterface& tab_list,
    tabs::TabInterface* tab) {
  if (GetIsProtectedPageErrorEnabled()) {
    SetErrorPageVisible(false);
  }

  // crbug.com/477278769: Do not open panel if glic panel is already open on tab
  // changed.
  if (contextual_tasks_panel_host_->IsPanelSuppressed()) {
    std::optional<ContextualTask> current_task = GetCurrentTask();
    bool was_open = false;
    if (current_task) {
      if (auto it =
              task_id_to_web_contents_cache_.find(current_task->GetTaskId());
          it != task_id_to_web_contents_cache_.end() && it->second) {
        was_open = it->second->is_open;
      }
    }
    UpdateOpenState(/*is_open=*/false);
    if (was_open && current_task) {
      if (auto it =
              task_id_to_web_contents_cache_.find(current_task->GetTaskId());
          it != task_id_to_web_contents_cache_.end() && it->second &&
          !it->second->is_open) {
        RecordCacheItemSessionEndMetrics(*it->second);
      }
    }
  }

  MaybeRebuildPanelForActiveTab(tab);
  bool was_panel_open = IsPanelOpenForContextualTask();
  bool web_contents_changed = UpdateWebContentsForActiveTab();
  UpdatePanelVisibility();
  // If panel was previously not open, it could have been opened by the
  // UpdatePanelVisibility() call above. Since UpdatePanelVisibility() will call
  // UpdateContextualTaskUI(), there is no need to call it here again.
  if (was_panel_open) {
    UpdateContextualTaskUI();
  }

  bool is_panel_currently_open = IsPanelOpenForContextualTask();
  if (!was_panel_open && is_panel_currently_open) {
    // Panel was previously closed but it is now open due to switching to a tab
    // with an affiliated task.
    RecordUserActionAndHistogram(
        "ContextualTasks.TabChange.UserAction.OpenSidePanel");
  } else if (was_panel_open && !is_panel_currently_open) {
    // Panel was previously open but it is now closed due to switching to a tab
    // without an affiliated task.
    RecordUserActionAndHistogram(
        "ContextualTasks.TabChange.UserAction.CloseSidePanel");
  } else if (was_panel_open && is_panel_currently_open) {
    RecordUserActionAndHistogram(base::StrCat(
        {"ContextualTasks.TabChange.UserAction.",
         web_contents_changed ? "ChangedThreads" : "StayedOnThread"}));
  }

  if (!is_panel_currently_open && tab && tab->GetContents()) {
    // If this tab was opened from a contextual tasks page (e.g. clicking a link
    // on a full tab AIM page), we should not log OpenFullTab.
    tabs::TabInterface* opener = tab_list.GetOpenerForTab(tab->GetHandle());
    bool opened_from_contextual_tasks =
        opener && opener->GetContents() &&
        ContextualTasksUiService::IsContextualTasksUrl(
            opener->GetContents()->GetLastCommittedURL());

    if (!opened_from_contextual_tasks &&
        ContextualTasksUiService::IsContextualTasksUrl(
            tab->GetContents()->GetLastCommittedURL())) {
      base::RecordAction(base::UserMetricsAction(
          "ContextualTasks.TabChange.UserAction.OpenFullTab"));
    }
  }

  ObserveWebContentsOnActiveTab();

  NotifyActiveTaskContextProvider();

  CleanUpUnusedWebContents();
}

content::WebContents*
ContextualTasksSidePanelCoordinator::GetPanelWebContentsForActiveTab() {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return nullptr;
  }

  base::Uuid task_id = task->GetTaskId();
  content::WebContents* web_contents;
  auto it = task_id_to_web_contents_cache_.find(task_id);
  if (it == task_id_to_web_contents_cache_.end()) {
    return nullptr;
  }

  web_contents = it->second->web_contents.get();

  return web_contents;
}

void ContextualTasksSidePanelCoordinator::MaybeCreateCachedWebContents(
    omnibox::ChromeAimEntryPoint entry_point) {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return;
  }

  base::Uuid task_id = task->GetTaskId();
  auto it = task_id_to_web_contents_cache_.find(task_id);
  if (it != task_id_to_web_contents_cache_.end()) {
    return;
  }

  // Reload the task's existing thread if its panel is pending a rebuild. The
  // rebuild is held back while the webview partition's cookies are still being
  // cleared after a web sign-out, or it would load signed in; see
  // `OnWebviewPartitionCookiesClearedAfterWebSignOut()`.
  if (tasks_pending_panel_rebuild_.contains(task_id)) {
    if (webview_cookie_clears_in_flight_ == 0) {
      RebuildCachedWebContentsForTask(task_id);
    }
    return;
  }

  // Create new WebContents for the task.
  if (auto* ui_service = GetUiService()) {
    ui_service->SetInitialEntryPointForTask(task_id, entry_point);
    std::optional<GURL> url;
    if (IsContextualTasksSidePanelRearchitectureEnabled()) {
      if (std::optional<GURL> initial_url =
              ui_service->GetInitialUrlForTask(task_id)) {
        url = *initial_url;
      } else if (!ui_service->IsTaskWaitingForUrl(task_id)) {
        url = ui_service->GetDefaultAiPageUrlForTask(task_id);
      }
      // Leave `url` unset when `IsTaskWaitingForUrl()` is true so `WebContents`
      // stays on its initial `NavigationEntry` and the first real navigation
      // replaces index 0 (`CanGoBack() == false`).
    } else {
      url = ui_service->GetContextualTaskUrlForTask(task_id);
    }
    std::unique_ptr<content::WebContents> wc =
        CreateWebContents(browser_window_);
    content::WebContents* web_contents = wc.get();
    if (IsContextualTasksSidePanelRearchitectureEnabled()) {
      UpdateContextualSearchWebContentsHelperForTask(
          contextual_search_service_, browser_window_,
          contextual_tasks_service_, this, web_contents, task_id);
      ContextualTasksPanelThreadObserver::CreateForWebContents(web_contents);
      if (url.has_value()) {
        // Apply required side panel URL params before the initial load, as the
        // `WebContents` is not attached to a side panel yet.
        url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
            *url, web_contents);
      }
    }
    // Insert into `task_id_to_web_contents_cache_` before calling `LoadURL()`
    // so that `IsWebContentsInPanel()` returns true during the initial
    // navigation check.
    task_id_to_web_contents_cache_[task_id] =
        std::make_unique<WebContentsCacheItem>(
            std::move(wc), /*is_open=*/true,
            base::BindOnce(&ContextualTasksSidePanelCoordinator::
                               RecordTimeToFirstContentfulPaint,
                           weak_ptr_factory_.GetWeakPtr()));
    if (url.has_value()) {
      web_contents->GetController().LoadURL(*url, content::Referrer(),
                                            ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                            std::string());
    }
  }
}

void ContextualTasksSidePanelCoordinator::CreateCachedWebContentsForTesting(
    base::Uuid task_id,
    bool is_open) {
  CHECK_IS_TEST();
  CHECK(!task_id_to_web_contents_cache_.contains(task_id));

  if (auto* ui_service = GetUiService()) {
    std::unique_ptr<content::WebContents> wc =
        CreateWebContents(browser_window_);
    content::WebContents* web_contents = wc.get();
    // Cache before `LoadURL()` so `IsWebContentsInPanel()` returns true on the
    // initial load.
    task_id_to_web_contents_cache_[task_id] =
        std::make_unique<WebContentsCacheItem>(
            std::move(wc), is_open,
            base::BindOnce(&ContextualTasksSidePanelCoordinator::
                               RecordTimeToFirstContentfulPaint,
                           weak_ptr_factory_.GetWeakPtr()));
    web_contents->GetController().LoadURL(
        ui_service->GetContextualTaskUrlForTask(task_id), content::Referrer(),
        ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  }
}

void ContextualTasksSidePanelCoordinator::Hide() {
  // Deactivate before closing the host so capture stops immediately when the
  // panel hides on tab switch.
  if (permission_controller_) {
    permission_controller_->SetActiveWebContents(nullptr);
  }
  SetErrorPageVisible(false);
  contextual_tasks_panel_host_->Close(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  MaybeRemoveImplicitTabContext();
  Observe(nullptr);

#if !BUILDFLAG(IS_ANDROID)
  onboarding_controller_->CloseBubble();
#endif

  NotifyActiveTaskContextProvider();
}

void ContextualTasksSidePanelCoordinator::Unhide() {
  // Keep a hidden side panel from reopening while the window is locked.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return;
  }

  closing_metrics_.reset();
  if (auto* cache_item = GetWebContentsCacheItemForWebContents(
          GetPanelWebContentsForActiveTab())) {
    if (!cache_item->has_open_session) {
      cache_item->has_open_session = true;
      ResetSessionMetrics(*cache_item);
    }
#if !BUILDFLAG(IS_ANDROID)
    onboarding_controller_->SetEntryPoint(cache_item->entry_point);
#endif
  }
  contextual_tasks_panel_host_->Show(
      ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
  // Activate the panel `WebContents` only when the host confirms the panel
  // reopened.
  if (permission_controller_ && IsPanelOpenForContextualTask()) {
    permission_controller_->SetActiveWebContents(GetActiveWebContents());
  }
  UpdateContextualTaskUI();
  ObserveWebContentsOnActiveTab();

  NotifyActiveTaskContextProvider();
}

void ContextualTasksSidePanelCoordinator::ObserveWebContentsOnActiveTab() {
  CHECK(browser_window_);

  if (!IsPanelOpenForContextualTask()) {
    Observe(nullptr);
    return;
  }

  tabs::TabInterface* active_tab_interface =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (!active_tab_interface) {
    return;
  }

  content::WebContents* web_contents = active_tab_interface->GetContents();
  if (web_contents) {
    Observe(web_contents);
  }
}

void ContextualTasksSidePanelCoordinator::UpdateContextualTaskUI() {
  content::WebContents* web_contents = GetActiveWebContents();

  if (!IsPanelOpenForContextualTask() || !web_contents) {
    return;
  }

  if (IsContextualTasksRearchitectureEnabled() ||
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    ContextualTasksWebContentsUserData::GetOrCreateForWebContents(web_contents)
        ->UpdateImplicitTabContext();
  } else if (auto* web_ui_interface = GetWebUiInterface(web_contents)) {
    web_ui_interface->OnActiveTabContextStatusChanged();
  }

  std::optional<ContextualTask> task = GetCurrentTask();
  if (task) {
    contextual_tasks_service_->SetLastActiveTask(task->GetTaskId());
  }
}

void ContextualTasksSidePanelCoordinator::MaybeDetachWebContents(
    content::WebContents* web_contents) {
  if (web_contents == GetActiveWebContents()) {
    // Stop capture before detaching the `WebContents` from the panel host.
    if (permission_controller_) {
      permission_controller_->SetActiveWebContents(nullptr);
    }
    contextual_tasks_panel_host_->SetWebContents(nullptr);
    if (permission_controller_) {
      permission_controller_->Update(nullptr);
    }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
    if (extensions_container_) {
      extensions_container_->SetWebContents(nullptr);
    }
#endif
  }
}

void ContextualTasksSidePanelCoordinator::MaybeRemoveImplicitTabContext(
    content::WebContents* web_contents) {
  if (!IsContextualTasksRearchitectureEnabled() &&
      !IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }
  content::WebContents* target =
      web_contents ? web_contents : GetActiveWebContents();
  if (auto* user_data =
          target ? ContextualTasksWebContentsUserData::FromWebContents(target)
                 : nullptr) {
    user_data->RemoveImplicitTabContext();
  }
}

void ContextualTasksSidePanelCoordinator::DisassociateTabFromTask(
    content::WebContents* web_contents) {
  if (!contextual_tasks_service_) {
    return;
  }
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents);
  std::optional<ContextualTask> task =
      contextual_tasks_service_->GetContextualTaskForTab(tab_id);
  if (task) {
    contextual_tasks_service_->DisassociateTabFromTask(task->GetTaskId(),
                                                       tab_id);
  }
}

bool ContextualTasksSidePanelCoordinator::ShouldPreserveTaskOnClose() const {
  if (!browser_window_ || !browser_window_->GetProfile() ||
      browser_window_->GetProfile()->IsOffTheRecord() ||
      (!HasResults() && !HasUnsubmittedInput())) {
    return false;
  }
  const bool can_resume_from_pinned_button =
      contextual_tasks::IsContextualTasksPinningV2Enabled() &&
      contextual_tasks::IsContextualTasksPinButtonInToolbarEnabled() &&
      (contextual_tasks::GetEffectivePinState(browser_window_->GetProfile()) ||
       contextual_tasks::IsContextualTasksEphemeralPinButtonRefactorEnabled());
  return contextual_tasks::IsContextualTasksEphemeralEntryPointEnabled() ||
         can_resume_from_pinned_button;
}

void ContextualTasksSidePanelCoordinator::DisassociateAllTabsFromCurrentTask() {
  if (!contextual_tasks_service_) {
    return;
  }
  std::optional<ContextualTask> current_task = GetCurrentTask();
  if (current_task) {
    if (ShouldPreserveTaskOnClose()) {
      return;
    }

    std::vector<SessionID> associated_tab_ids =
        contextual_tasks_service_->GetTabsAssociatedWithTask(
            current_task->GetTaskId());
    for (SessionID tab_id : associated_tab_ids) {
      contextual_tasks_service_->DisassociateTabFromTask(
          current_task->GetTaskId(), tab_id);
    }
  } else {
    TabListInterface* tab_list = TabListInterface::From(browser_window_);
    if (tab_list) {
      tabs::TabInterface* active_tab_interface = tab_list->GetActiveTab();
      if (active_tab_interface && active_tab_interface->GetContents()) {
        DisassociateTabFromTask(active_tab_interface->GetContents());
      }
    }
  }
}

void ContextualTasksSidePanelCoordinator::DisassociateActiveTabOnClose() {
  if (ShouldPreserveTaskOnClose()) {
    return;
  }
  tabs::TabInterface* active_tab =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (!active_tab || !active_tab->GetContents()) {
    return;
  }
  DisassociateTabFromTask(active_tab->GetContents());
  // The tab is no longer associated with a task, so it no longer needs a
  // closed state.
  tabs_with_closed_panel_.erase(active_tab->GetHandle());
}

bool ContextualTasksSidePanelCoordinator::IsPanelOpenOnOtherTabOfTask(
    const base::Uuid& task_id) {
  auto it = task_id_to_web_contents_cache_.find(task_id);
  if (it == task_id_to_web_contents_cache_.end() || !it->second->is_open) {
    return false;
  }
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  const std::vector<SessionID> task_tab_ids =
      contextual_tasks_service_->GetTabsAssociatedWithTask(task_id);
  return std::ranges::any_of(
      tab_list->GetAllTabs(), [&](tabs::TabInterface* tab) {
        return tab != active_tab && tab->GetContents() &&
               !tabs_with_closed_panel_.contains(tab->GetHandle()) &&
               std::ranges::contains(
                   task_tab_ids,
                   sessions::SessionTabHelper::IdForTab(tab->GetContents()));
      });
}

bool ContextualTasksSidePanelCoordinator::IsTaskAssociatedWithTabInWindow(
    const base::Uuid& task_id) const {
  std::set<SessionID> tab_ids =
      GetAllTabIdsInTabList(TabListInterface::From(browser_window_));
  return std::ranges::any_of(
      contextual_tasks_service_->GetTabsAssociatedWithTask(task_id),
      [&](SessionID tab_id) { return tab_ids.contains(tab_id); });
}

bool ContextualTasksSidePanelCoordinator::IsPanelOpenOnTabOfTask(
    const base::Uuid& task_id) const {
  const std::vector<SessionID> task_tab_ids =
      contextual_tasks_service_->GetTabsAssociatedWithTask(task_id);
  return std::ranges::any_of(
      TabListInterface::From(browser_window_)->GetAllTabs(),
      [&](tabs::TabInterface* tab) {
        return tab->GetContents() &&
               !tabs_with_closed_panel_.contains(tab->GetHandle()) &&
               std::ranges::contains(
                   task_tab_ids,
                   sessions::SessionTabHelper::IdForTab(tab->GetContents()));
      });
}

void ContextualTasksSidePanelCoordinator::MaybeRestorePanelForTab(
    tabs::TabInterface* tab) {
  ContextualTasksUiService* ui_service = GetUiService();
  if (!ShouldRestoreSidePanelOnTabRestore() || !ui_service ||
      !contextual_tasks_service_) {
    return;
  }
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  auto* restore_data =
      contents ? ContextualTasksTabRestoreData::FromWebContents(contents)
               : nullptr;
  if (!restore_data) {
    return;
  }
  base::Uuid task_id = restore_data->task_id();
  GURL thread_url = restore_data->thread_url();
  contents->RemoveUserData(ContextualTasksTabRestoreData::UserDataKey());

  if (!ui_service->IsRestorableSidePanelUrl(thread_url)) {
    thread_url = GURL();
  }

  // Rejoin the task if it still exists. Otherwise, start a new task for the
  // saved page, since a task without a known thread is deleted with its last
  // tab.
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(contents);
  ui_service->AssociateWebContentsToTask(contents, task_id);
  if (!std::ranges::contains(
          contextual_tasks_service_->GetTabsAssociatedWithTask(task_id),
          tab_id)) {
    if (!thread_url.is_valid()) {
      return;
    }
    task_id =
        contextual_tasks_service_->CreateTaskFromUrl(thread_url).GetTaskId();
    ui_service->AssociateWebContentsToTask(contents, task_id);
  }

  // If no other tab in this window shows the task's panel, recreate it with the
  // saved page when the tab becomes active.
  if (!task_id_to_web_contents_cache_.contains(task_id)) {
    if (thread_url.is_valid()) {
      ui_service->SetInitialUrlForTask(task_id, thread_url);
    }
    tasks_pending_panel_rebuild_[task_id] =
        ContextualTasksPanelController::EntrySource::kOther;
  }
}

void ContextualTasksSidePanelCoordinator::MaybeRebuildPanelForActiveTab(
    tabs::TabInterface* active_tab) {
  // Keep cached tab panels from rebuilding on tab switches while locked.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return;
  }

  // If the panel was closed on this tab, `Show()` rebuilds the WebContents when
  // the panel is reopened. Rebuilds are held back while the webview partition's
  // cookies are being cleared after a web sign-out, see
  // `OnWebviewPartitionCookiesClearedAfterWebSignOut()`.
  if (tasks_pending_panel_rebuild_.empty() || !active_tab ||
      tabs_with_closed_panel_.contains(active_tab->GetHandle()) ||
      webview_cookie_clears_in_flight_ > 0) {
    return;
  }
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task || !tasks_pending_panel_rebuild_.contains(task->GetTaskId())) {
    return;
  }
  RebuildCachedWebContentsForTask(task->GetTaskId());
}

void ContextualTasksSidePanelCoordinator::RebuildCachedWebContentsForTask(
    base::Uuid task_id) {
  auto pending_it = tasks_pending_panel_rebuild_.find(task_id);
  if (pending_it == tasks_pending_panel_rebuild_.end()) {
    return;
  }
  EntrySource entry_source = pending_it->second;
  tasks_pending_panel_rebuild_.erase(pending_it);

  ContextualTasksUiService* ui_service = GetUiService();
  if (!ui_service || task_id_to_web_contents_cache_.contains(task_id)) {
    return;
  }

  std::unique_ptr<content::WebContents> wc = CreateWebContents(browser_window_);
  content::WebContents* web_contents = wc.get();
  // Size the WebContents to match the active panel, in case it loads in the
  // background before it's attached to the side panel view.
  if (content::WebContents* active_web_contents = GetActiveWebContents()) {
    web_contents->Resize(active_web_contents->GetContainerBounds());
  }
  auto cache_item =
      std::make_unique<WebContentsCacheItem>(std::move(wc), /*is_open=*/true);
  cache_item->entry_source = entry_source;
  // The panel was already open for this task, so don't record open latency or
  // session duration metrics for the rebuilt WebContents.
  cache_item->open_time_ticks = base::TimeTicks();
  // Keep the saved page, if any, in case the tab is closed again before the
  // panel loads it.
  cache_item->restored_url =
      ui_service->GetCreationUrlForTask(task_id).value_or(GURL());
  // Insert into `task_id_to_web_contents_cache_` before loading so that
  // `IsWebContentsInPanel()` returns true during the initial navigation check.
  task_id_to_web_contents_cache_[task_id] = std::move(cache_item);

  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    UpdateContextualSearchWebContentsHelperForTask(
        contextual_search_service_, browser_window_, contextual_tasks_service_,
        this, web_contents, task_id);
    ContextualTasksPanelThreadObserver::CreateForWebContents(web_contents);
    // Load the task's saved page if it has one, e.g. from a reopened tab.
    if (std::optional<GURL> initial_url =
            ui_service->GetInitialUrlForTask(task_id)) {
      OnThreadUrlForRebuiltWebContents(task_id, web_contents->GetWeakPtr(),
                                       *initial_url);
      return;
    }
    ui_service->GetThreadUrlFromTaskId(
        task_id, base::BindOnce(&ContextualTasksSidePanelCoordinator::
                                    OnThreadUrlForRebuiltWebContents,
                                weak_ptr_factory_.GetWeakPtr(), task_id,
                                web_contents->GetWeakPtr()));
    return;
  }

  web_contents->GetController().LoadURL(
      ui_service->GetContextualTaskUrlForTask(task_id), content::Referrer(),
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
}

void ContextualTasksSidePanelCoordinator::OnThreadUrlForRebuiltWebContents(
    const base::Uuid& task_id,
    base::WeakPtr<content::WebContents> web_contents,
    GURL url) {
  if (!web_contents || !url.is_valid()) {
    return;
  }
  auto it = task_id_to_web_contents_cache_.find(task_id);
  if (it == task_id_to_web_contents_cache_.end() ||
      it->second->web_contents.get() != web_contents.get()) {
    return;
  }
  url = ContextualTasksUiService::AddRequiredSidePanelUrlChanges(
      url, web_contents.get());
  web_contents->GetController().LoadURL(url, content::Referrer(),
                                        ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                        std::string());
}

void ContextualTasksSidePanelCoordinator::UpdateOpenState(bool is_open) {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return;
  }
  auto it = task_id_to_web_contents_cache_.find(task->GetTaskId());

  if (ShouldScopeSidePanelStateToTab()) {
    // Track the closed state per tab so that other tabs associated with the
    // task keep their open panel.
    tabs::TabInterface* active_tab =
        TabListInterface::From(browser_window_)->GetActiveTab();
    if (!active_tab) {
      return;
    }
    if (is_open) {
      tabs_with_closed_panel_.erase(active_tab->GetHandle());
      if (it != task_id_to_web_contents_cache_.end()) {
        if (!it->second->has_open_session) {
          it->second->has_open_session = true;
          ResetSessionMetrics(*it->second);
        }
        it->second->is_open = true;
      }
    } else {
      tabs_with_closed_panel_.insert(active_tab->GetHandle());
      if (it != task_id_to_web_contents_cache_.end() &&
          !IsPanelOpenOnTabOfTask(task->GetTaskId())) {
        it->second->is_open = false;
      }
      CloseLensSessionForTab(active_tab);
    }
    return;
  }

  if (it != task_id_to_web_contents_cache_.end()) {
    if (is_open && !it->second->has_open_session) {
      it->second->has_open_session = true;
      ResetSessionMetrics(*it->second);
    }
    it->second->is_open = is_open;
  }

  if (!is_open) {
    CloseLensSessionsForTask(*task);
  }
}

bool ContextualTasksSidePanelCoordinator::ShouldBeOpen() {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return false;
  }
  tabs::TabInterface* active_tab =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (active_tab && tabs_with_closed_panel_.contains(active_tab->GetHandle())) {
    return false;
  }
  auto it = task_id_to_web_contents_cache_.find(task->GetTaskId());
  if (it != task_id_to_web_contents_cache_.end()) {
    return it->second->is_open;
  }
  return false;
}

GURL ContextualTasksSidePanelCoordinator::GetActiveResultsUrl() const {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return GURL();
  }

  auto cache_it = task_id_to_web_contents_cache_.find(task->GetTaskId());
  if (cache_it == task_id_to_web_contents_cache_.end() || !cache_it->second ||
      !cache_it->second->web_contents) {
    return GURL();
  }

  content::WebContents* web_contents = cache_it->second->web_contents.get();
  GURL url;
  if (ContextualTasksUIInterface* web_ui_interface =
          GetWebUiInterface(web_contents)) {
    // Pre-rearchitecture, the Google results page is embedded inside the
    // chrome://contextual-tasks WebUI.
    url = web_ui_interface->GetInnerFrameUrl();
  } else {
    // Post-rearchitecture, the Google results page is loaded directly in the
    // panel `WebContents`.
    url = web_contents->GetVisibleURL();
  }

  return url.SchemeIsHTTPOrHTTPS() ? url : GURL();
}

bool ContextualTasksSidePanelCoordinator::IsShowingLensResults() const {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return false;
  }

  auto cache_it = task_id_to_web_contents_cache_.find(task->GetTaskId());
  if (cache_it == task_id_to_web_contents_cache_.end() || !cache_it->second ||
      !cache_it->second->web_contents) {
    return false;
  }

  ContextualTasksUiService* ui_service = GetUiService();
  if (!ui_service) {
    return false;
  }

  const GURL url = GetActiveResultsUrl();
  if (url.is_empty()) {
    // If the URL is empty, but Lens opened the side panel coordinator, assume
    // that the URL is being generated async and will soon have results.
    return cache_it->second->entry_source ==
           ContextualTasksPanelController::EntrySource::kLensOverlay;
  }

  return !ui_service->IsAiUrl(url) &&
         ui_service->IsValidSearchResultsPage(url);
}

bool ContextualTasksSidePanelCoordinator::IsShowingAimResults() const {
  std::optional<ContextualTask> task = GetCurrentTask();
  if (!task) {
    return false;
  }

  auto cache_it = task_id_to_web_contents_cache_.find(task->GetTaskId());
  if (cache_it == task_id_to_web_contents_cache_.end() || !cache_it->second ||
      !cache_it->second->web_contents) {
    return task->GetThread().has_value();
  }

  ContextualTasksUiService* ui_service = GetUiService();
  if (!ui_service) {
    return false;
  }

  const GURL url = GetActiveResultsUrl();
  if (!url.is_empty()) {
    return ui_service->IsAiUrl(url) &&
           !ContextualTasksUI::IsZeroState(url, ui_service);
  }

  // Pre-rearchitecture, the side panel `WebContents` loads
  // chrome://contextual-tasks before the embedded inner frame commits the
  // thread's HTTP/HTTPS URL (and in tests, a `Thread` may be attached to the
  // task without navigating the embedded frame). In that state,
  // `GetActiveResultsUrl()` is empty even though the task already has an
  // active thread.
  return task->GetThread().has_value();
}

void ContextualTasksSidePanelCoordinator::CloseLensSessionsForTask(
    const ContextualTask& task) {
  TabListInterface* tab_list = TabListInterface::From(browser_window_);
  const auto associated_tab_ids =
      contextual_tasks_service_->GetTabsAssociatedWithTask(task.GetTaskId());

  for (int i = 0; i < tab_list->GetTabCount(); ++i) {
    tabs::TabInterface* tab = tab_list->GetTab(i);
    auto it =
        std::find(associated_tab_ids.begin(), associated_tab_ids.end(),
                  sessions::SessionTabHelper::IdForTab(tab->GetContents()));
    if (it != associated_tab_ids.end()) {
      CloseLensSessionForTab(tab);
    }
  }
}

void ContextualTasksSidePanelCoordinator::CloseLensSessionForTab(
    tabs::TabInterface* tab) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* lens_controller = LensSearchController::From(tab);
      lens_controller && !lens_controller->IsOff()) {
    lens_controller->CloseLensAsync(
        lens::LensOverlayDismissalSource::kSidePanelCloseButton);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ContextualTasksSidePanelCoordinator::CloseLensSessionIfActive(
    tabs::TabInterface* tab_interface,
    omnibox::ChromeAimEntryPoint entry_point,
    ContextualTasksPanelController::EntrySource entry_source) {
#if !BUILDFLAG(IS_ANDROID)
  if (entry_point != omnibox::ChromeAimEntryPoint::
                         DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON &&
      entry_source !=
          ContextualTasksPanelController::EntrySource::kEphemeralToolbarButton) {
    return;
  }

  auto* search_controller = LensSearchController::From(tab_interface);
  if (search_controller && search_controller->IsActive()) {
    search_controller->CloseLensSync(
        lens::LensOverlayDismissalSource::kUnexpectedSidePanelOpen);
  }
#endif
}

std::pair<std::optional<base::Uuid>,
          contextual_search::ContextualSearchSessionHandle*>
ContextualTasksSidePanelCoordinator::GetSessionHandleForActiveTabOrPanel() {
  content::WebContents* web_contents = nullptr;
  if (IsPanelOpenForContextualTask()) {
    web_contents = GetActiveWebContents();
  } else {
    tabs::TabInterface* active_tab_interface =
        TabListInterface::From(browser_window_)->GetActiveTab();
    if (active_tab_interface) {
      web_contents = active_tab_interface->GetContents();
      auto* ui_service = GetUiService();
      auto* user_data =
          web_contents ? ContextualTasksWebContentsUserData::FromWebContents(
                             web_contents)
                       : nullptr;
      if (web_contents) {
        // Pre-rearchitecture, full-tab AI Mode is at
        // `chrome://contextual-tasks` (`IsContextualTasksUrl`).
        // Post-rearchitecture, it is a Search AI Mode page whose thread task is
        // set on `ContextualTasksWebContentsUserData`.
        const bool is_full_tab_ai_mode_thread =
            user_data && user_data->task_id().has_value();
        if (!is_full_tab_ai_mode_thread &&
            (!ui_service ||
             !ui_service->IsContextualTasksUrl(web_contents->GetURL()))) {
          web_contents = nullptr;
        }
      }
    }
  }

  if (!web_contents) {
    return {std::nullopt, nullptr};
  }

  ContextualSearchWebContentsHelper* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents);
  auto task_id = helper ? helper->task_id() : std::nullopt;
  if (!task_id.has_value()) {
    return {std::nullopt, nullptr};
  }

  return {task_id, helper->GetSessionForTask(task_id.value())};
}

void ContextualTasksSidePanelCoordinator::NotifyActiveTaskContextProvider() {
  active_task_context_provider_->RefreshContext();
}

void ContextualTasksSidePanelCoordinator::AttachTabsToTask(
    const base::Uuid& task_id,
    const std::vector<tabs::TabHandle>& tab_handles) {
#if !BUILDFLAG(IS_ANDROID)
  if (!browser_window_ || !CanShareTabContext(browser_window_->GetProfile())) {
    return;
  }

  auto it = task_id_to_web_contents_cache_.find(task_id);
  content::WebContents* panel_contents =
      it != task_id_to_web_contents_cache_.end()
          ? it->second->web_contents.get()
          : GetActiveWebContents();

  ContextualTasksWebContentsUserData* user_data = nullptr;
  if ((IsContextualTasksRearchitectureEnabled() ||
       IsContextualTasksSidePanelRearchitectureEnabled()) &&
      panel_contents) {
    user_data = ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
        panel_contents);
  }
  contextual_search::ContextualSearchSessionHandle* session_handle = nullptr;
  if (panel_contents) {
    if (auto* helper = ContextualSearchWebContentsHelper::FromWebContents(
            panel_contents)) {
      session_handle = helper->GetSessionForTask(task_id);
      if (!session_handle) {
        session_handle = helper->session_handle();
      }
    }
  }
  if (!session_handle) {
    session_handle = GetContextualSearchSessionHandleForPanel();
  }

  const Profile* const profile = browser_window_->GetProfile();
  for (tabs::TabHandle tab_handle : tab_handles) {
    tabs::TabInterface* tab = GetTabForProfile(tab_handle.raw_value(), profile);
    if (!tab || !tab->GetContents()) {
      continue;
    }
    content::WebContents* tab_contents = tab->GetContents();
    const GURL& url = tab_contents->GetLastCommittedURL();
    if (!IsUrlValidForContextSharing(url)) {
      continue;
    }

    SessionID session_id = sessions::SessionTabHelper::IdForTab(tab_contents);
    if (!session_id.is_valid()) {
      continue;
    }

    if (session_handle) {
      if (user_data) {
        user_data->OnManualTabContextAdded(url, session_id);
      }
      // If this tab is already staged/selected in the composebox (either
      // pending delayed upload or uploaded) but not yet committed in a query,
      // remove the existing uncommitted file/token to avoid duplicating it.
      const auto uploaded_tokens = session_handle->GetUploadedContextTokens();
      const auto attached_tabs = session_handle->GetTabContextState().attached;
      for (const auto& attached_tab : attached_tabs) {
        if (attached_tab.tab_id == session_id &&
            (attached_tab.pending_delayed_upload ||
             std::ranges::contains(uploaded_tokens,
                                   attached_tab.context_token))) {
          if (user_data) {
            user_data->OnTabContextRemoved(attached_tab.context_token);
          }
          session_handle->DeleteTabContext(attached_tab.context_token);
        }
      }

      base::RepeatingClosure on_context_uploaded = base::BindRepeating(
          [](base::WeakPtr<ContextualTasksSidePanelCoordinator> weak_this,
             base::WeakPtr<content::WebContents> weak_panel_contents) {
            if (weak_panel_contents) {
              if (auto* user_data =
                      ContextualTasksWebContentsUserData::FromWebContents(
                          weak_panel_contents.get())) {
                if (auto model = user_data->GetOrCreateInputStateModel()) {
                  model->OnContextChanged();
                }
              }
            }
            if (weak_this) {
              weak_this->NotifyActiveTaskContextProvider();
            }
          },
          weak_ptr_factory_.GetWeakPtr(),
          panel_contents ? panel_contents->GetWeakPtr() : nullptr);

      auto result = CaptureAndUploadTabContext(
          tab_handle, profile, session_handle, std::move(on_context_uploaded),
          browser_window_, user_data);
      base::UnguessableToken token =
          result.has_value() ? *result : session_handle->CreateContextToken();
      if (!result.has_value() && active_task_context_provider_) {
        active_task_context_provider_->AddLocalTabUnderline(tab_handle,
                                                            panel_contents);
      }
      if (user_data) {
        user_data->RecordTabIdMapping(tab_handle, session_id);
        if (result.has_value()) {
          user_data->AssociateTabWithTask(session_id);
        }
      }
      if (omnibox::IsTabDeselectionInComposeboxEnabled() ||
          IsContextualTasksRearchitectureEnabled() ||
          IsContextualTasksSidePanelRearchitectureEnabled()) {
        session_handle->RemoveDeselectedTab(session_id);
      }
      session_handle->AttachTabPendingUpload(
          token, session_id, url, base::UTF16ToUTF8(tab_contents->GetTitle()));
    } else if (active_task_context_provider_) {
      active_task_context_provider_->AddLocalTabUnderline(tab_handle,
                                                          panel_contents);
    }
  }

  if (user_data) {
    if (auto model = user_data->GetOrCreateInputStateModel()) {
      model->OnContextChanged();
    }
  }

  NotifyActiveTaskContextProvider();
#endif
}

size_t ContextualTasksSidePanelCoordinator::GetNumberOfActiveTasks() const {
  return task_id_to_web_contents_cache_.size();
}

void ContextualTasksSidePanelCoordinator::OnSurfaceStateChanged(
    ContextualTasksPanelHost::SurfaceState state,
    ContextualTasksPanelHost::StateChangeReason reason) {
  // Attach WebContents upon initial panel creation.
  if (state == ContextualTasksPanelHost::SurfaceState::kVisible &&
      reason == ContextualTasksPanelHost::StateChangeReason::kSystemAction) {
    UpdateWebContentsForActiveTab();
    UpdateContextualTaskUI();
  } else {
    NotifyActiveTaskContextProvider();
  }

  if (state == ContextualTasksPanelHost::SurfaceState::kVisible) {
    if (permission_controller_) {
      // Activate on surface show to cover direct `SidePanelUI` switches (such
      // as returning from another side panel entry) that bypass
      // `Show()`/`Unhide()`.
      permission_controller_->SetActiveWebContents(GetActiveWebContents());
      permission_controller_->RefreshContentSettingsIcons();
    }
    StartShownDurationSegment();
  } else if (state == ContextualTasksPanelHost::SurfaceState::kClosed) {
    RecordShownDurationSegment();
    if (permission_controller_) {
      permission_controller_->InvalidateChipTokens();
      // Deactivate on surface close to cover side panel replacement (such as
      // switching to Bookmarks) that bypasses `Close()`/`Hide()`.
      permission_controller_->SetActiveWebContents(nullptr);
    }
    MaybeRemoveImplicitTabContext();
#if !BUILDFLAG(IS_ANDROID)
    onboarding_controller_->CloseBubble();
#endif
    if (reason == ContextualTasksPanelHost::StateChangeReason::kUserAction) {
      if (closing_metrics_.has_value()) {
        switch (closing_metrics_->entry_source) {
          case EntrySource::kLensOverlay:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.LensOverlay");
            break;
          case EntrySource::kAiModeLinkClick:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.AiModeLinkClick");
            break;
          case EntrySource::kAioToCobr:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.AioToCobr");
            break;
          case EntrySource::kAbaOnRamp:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.AbaOnRamp");
            break;
          case EntrySource::kAskGoogle:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.AskGoogle");
            break;
          case EntrySource::kEphemeralToolbarButton:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close."
                "EphemeralToolbarButton");
            break;
          case EntrySource::kPermanentToolbarButton:
            if (contextual_tasks::IsContextualTasksPinningV2Enabled()) {
              RecordUserActionAndHistogram(
                  "ContextualTasks.SidePanel.UserAction.Close."
                  "PermanentToolbarButton");
            } else {
              RecordUserActionAndHistogram(
                  "ContextualTasks.SidePanel.UserAction.Close.Other");
            }
            break;
          default:
            RecordUserActionAndHistogram(
                "ContextualTasks.SidePanel.UserAction.Close.Other");
            break;
        }
        base::UmaHistogramBoolean(
            "ContextualTasks.SidePanel.UserAction.CloseHadLinkClick",
            closing_metrics_->had_link_click);
        if (closing_metrics_->time_since_last_link_click.has_value()) {
          base::UmaHistogramLongTimes100(
              "ContextualTasks.SidePanel.TimeFromLastLinkClickToClose",
              *closing_metrics_->time_since_last_link_click);
        }
      }
      if (auto* ui_service = GetUiService()) {
        ui_service->ShowUndoSnackbar(browser_window_);
      }
    }
    closing_metrics_.reset();
  }

  observers_.Notify(
      &ContextualTasksPanelController::Observer::OnSurfaceStateChanged, state,
      reason);
}

std::optional<std::string_view>
ContextualTasksSidePanelCoordinator::GetActiveTaskEntryPointMetricVariant() {
  content::WebContents* active_web_contents = GetActiveWebContents();
  if (!active_web_contents) {
    return std::nullopt;
  }
  const WebContentsCacheItem* cache_item =
      GetWebContentsCacheItemForWebContents(active_web_contents);
  if (!cache_item) {
    return std::nullopt;
  }
  return GetEntryPointMetricVariant(cache_item->entry_point,
                                    cache_item->entry_source);
}

void ContextualTasksSidePanelCoordinator::StartShownDurationSegment() {
  // The host can report `kVisible` more than once for the same visible
  // segment. Keep timing from the first one.
  if (!shown_duration_segment_start_ticks_.is_null()) {
    return;
  }

  std::optional<std::string_view> variant =
      GetActiveTaskEntryPointMetricVariant();
  if (!variant) {
    return;
  }

  shown_duration_segment_variant_ = *variant;
  shown_duration_segment_start_ticks_ = base::TimeTicks::Now();
}

void ContextualTasksSidePanelCoordinator::RecordShownDurationSegment() {
  if (shown_duration_segment_start_ticks_.is_null()) {
    return;
  }

  // Uses the same bucketing as `SidePanel.ContextualTasks.ShownDuration` so the
  // two can be compared.
  base::UmaHistogramLongTimes(
      base::StrCat({"ContextualTasks.SidePanel.ShownDuration.",
                    shown_duration_segment_variant_}),
      base::TimeTicks::Now() - shown_duration_segment_start_ticks_);
  shown_duration_segment_start_ticks_ = base::TimeTicks();
}

void ContextualTasksSidePanelCoordinator::
    RestartShownDurationSegmentIfEntryPointChanged() {
  if (shown_duration_segment_start_ticks_.is_null()) {
    return;
  }

  if (GetActiveTaskEntryPointMetricVariant() ==
      shown_duration_segment_variant_) {
    return;
  }

  RecordShownDurationSegment();
  StartShownDurationSegment();
}

void ContextualTasksSidePanelCoordinator::MoveTaskUiToNewTab() {
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (!IsContextualTasksSidePanelRearchitectureExpandToFullTabEnabled()) {
      return;
    }
    if (ContextualTasksUIBase* toolbar_ui =
            ContextualTasksUIBase::FromWebContents(GetToolbarWebContents())) {
      toolbar_ui->MoveTaskUiToNewTab();
    }
    return;
  }
  content::WebContents* web_contents = GetActiveWebContents();
  if (!web_contents) {
    return;
  }
  if (auto* web_ui_interface = GetWebUiInterface(web_contents)) {
    web_ui_interface->MoveTaskUiToNewTab();
  }
}

void ContextualTasksSidePanelCoordinator::SetErrorPageVisible(bool visible) {
  if (!contextual_tasks_panel_host_) {
    return;
  }
  if (visible && !GetIsProtectedPageErrorEnabled()) {
    return;
  }
  contextual_tasks_panel_host_->SetErrorPageVisible(visible);
}

bool ContextualTasksSidePanelCoordinator::IsErrorPageVisible() const {
  return contextual_tasks_panel_host_ &&
         contextual_tasks_panel_host_->IsErrorPageVisible();
}

std::optional<tabs::TabHandle>
ContextualTasksSidePanelCoordinator::GetAutoSuggestedTabHandle() {
  auto* web_contents = GetActiveWebContents();
  if (IsContextualTasksRearchitectureEnabled() ||
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    auto* user_data =
        web_contents
            ? ContextualTasksWebContentsUserData::FromWebContents(web_contents)
            : nullptr;
    return user_data ? user_data->GetAutoSuggestedTabHandle() : std::nullopt;
  }
  auto* web_ui_interface = GetWebUiInterface(web_contents);
  if (!web_ui_interface ||
      !web_ui_interface->IsActiveTabContextSuggestionShowing()) {
    return std::nullopt;
  }

  const Profile* const profile =
      browser_window_ ? browser_window_->GetProfile() : nullptr;
  if (!profile) {
    return std::nullopt;
  }

  if (auto* manager = web_ui_interface->GetAutoSuggestionManager()) {
    if (const auto* suggestion = manager->GetCurrentSuggestion()) {
      if (GetTabForProfile(suggestion->tab_id, profile)) {
        return tabs::TabHandle(suggestion->tab_id);
      }
    }
  }

  TabListInterface* const tab_list = TabListInterface::From(browser_window_);
  tabs::TabInterface* const active_tab_interface =
      tab_list ? tab_list->GetActiveTab() : nullptr;
  return (active_tab_interface && active_tab_interface->GetProfile() == profile)
             ? std::make_optional(active_tab_interface->GetHandle())
             : std::nullopt;
}

void ContextualTasksSidePanelCoordinator::RecordSessionEndMetrics() {
  if (in_cobrowsing_session_) {
    base::UmaHistogramBoolean("ContextualTasks.Session.Completed", true);
  }
  in_cobrowsing_session_ = false;

  for (auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (!cache_item) {
      continue;
    }
    RecordCacheItemSessionEndMetrics(*cache_item);
  }
}

void ContextualTasksSidePanelCoordinator::OnEligibilityChange(
    bool is_eligible) {
  if (!is_eligible) {
    if (ShouldClosePanelWhenNotEligible()) {
      if (IsPanelOpenForContextualTask()) {
        Close();
      }
      task_id_to_web_contents_cache_.clear();
      tasks_pending_panel_rebuild_.clear();
      tabs_with_closed_panel_.clear();
    } else if (is_signed_in_to_web_ && IsSignedInToWebPerIdentityManager()) {
      // Eligibility was lost for an identity reason while the user stays
      // signed in on the web, e.g. the primary account's refresh token was
      // revoked, or only a secondary account remains in the cookie jar.
      // `OnAccountsInCookieUpdated()` only resets the panel on a full web
      // sign-out, so reset it here instead. A stale cookie jar is left to the
      // fresh update that follows it.
      ResetWebContentsToZeroStateAfterWebSignOut();
    }
  }
#if !BUILDFLAG(IS_ANDROID)
  if (IsContextualTasksEphemeralPinButtonRefactorEnabled()) {
    UpdatePinButtonVisibilityState(browser_window_);
  } else if (browser_window_ && BrowserActions::From(browser_window_)) {
    if (auto* action_item = actions::ActionManager::Get().FindAction(
            kActionSidePanelShowContextualTasks,
            BrowserActions::From(browser_window_)->root_action_item())) {
      action_item->SetVisible(
          EntryPointEligibilityManager::IsPinningEligible(
              browser_window_->GetProfile()));
    }
  }
#endif
}

bool ContextualTasksSidePanelCoordinator::ShouldClosePanelWhenNotEligible()
    const {
  // Entry point eligibility also drops when the user signs out of their Google
  // account mid-session, but desktop users can keep using the side panel while
  // signed out. `OnAccountsInCookieUpdated` resets any open panel to a
  // signed-out zero state instead, so only close the panel when it is no
  // longer available at all, or when eligibility was lost for a reason other
  // than identity (e.g. the feature, the content sharing policy, or AIM
  // eligibility was turned off mid-session).
  ContextualTasksUiService* ui_service = GetUiService();
  ContextualTasksEligibilityManager* eligibility_manager =
      ui_service ? ui_service->GetEligibilityManager() : nullptr;
  return !eligibility_manager || !eligibility_manager->IsSidePanelAvailable() ||
         !eligibility_manager->IsEligibleWithoutIdentity();
}

bool ContextualTasksSidePanelCoordinator::IsSignedInToWebPerIdentityManager()
    const {
  const signin::IdentityManager* identity_manager =
      identity_manager_observation_.GetSource();
  if (!identity_manager) {
    return false;
  }
  const signin::AccountsInCookieJarInfo cookie_jar =
      identity_manager->GetAccountsInCookieJar();
  return cookie_jar.AreAccountsFresh() &&
         !cookie_jar.GetPotentiallyInvalidSignedInAccounts().empty();
}

void ContextualTasksSidePanelCoordinator::AddObserver(
    ContextualTasksPanelController::Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextualTasksSidePanelCoordinator::RemoveObserver(
    ContextualTasksPanelController::Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ContextualTasksSidePanelCoordinator::NotifyExpandToFullTabStateChanged() {
  for (auto& observer : observers_) {
    observer.ExpandToFullTabStateChanged();
  }
}

void ContextualTasksSidePanelCoordinator::NotifyResultsPageChanged() {
  observers_.Notify(
      &ContextualTasksPanelController::Observer::OnResultsPageChanged);
}

bool ContextualTasksSidePanelCoordinator::CanExpandToFullTab() const {
  content::WebContents* web_contents = GetActiveWebContents();
  if (!web_contents) {
    return false;
  }
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (!IsContextualTasksSidePanelRearchitectureExpandToFullTabEnabled()) {
      return false;
    }
    ContextualTasksUIBase* toolbar_ui =
        ContextualTasksUIBase::FromWebContents(GetToolbarWebContents());
    return toolbar_ui ? toolbar_ui->CanExpandToFullTab() : false;
  }
  auto* web_ui_interface = GetWebUiInterface(web_contents);
  return web_ui_interface ? web_ui_interface->CanExpandToFullTab() : false;
}

void ContextualTasksSidePanelCoordinator::ShowPageInfoBubble(
    bool is_pointer_interaction) {
  if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  // Consume the one-shot reopen suppression flag before returning on missing
  // contents so a click with no active WebContents does not leave suppression
  // armed for the next click.
  if (page_info_bubble_suppressor_.ShouldSuppressBubbleShow(
          is_pointer_interaction)) {
    return;
  }
#endif

  content::WebContents* contents = GetActiveWebContents();
  if (!contents) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(browser_window_);
  if (!browser_view) {
    return;
  }

  views::BubbleAnchor specification_anchor = GetSuperGButtonAnchor();
  if (specification_anchor.IsNull()) {
    return;
  }

  PageInfoBubbleSpecification::Builder builder(
      specification_anchor, browser_view->GetWidget()->GetNativeWindow(),
      contents, contents->GetVisibleURL());
  builder.SetSurface(PageInfo::Surface::kContextualTasks);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Deliberately does not bind `specification_anchor`: this callback outlives
  // the anchored bubble, and the anchor holds a raw pointer to a WebUI
  // `ui::TrackedElement` owned by the side panel document. The anchor is
  // re-resolved when the menu is actually shown instead.
  builder.SetOnExtensionsClickedCallback(base::BindRepeating(
      &ContextualTasksSidePanelCoordinator::OnSeeExtensionsClicked,
      weak_ptr_factory_.GetWeakPtr()));
#endif
  std::unique_ptr<PageInfoBubbleSpecification> specification = builder.Build();

  views::BubbleDialogDelegateView* const bubble =
      PageInfoBubbleView::CreatePageInfoBubble(std::move(specification));

  page_info_bubble_suppressor_.Observe(bubble->GetWidget());

  bubble->GetWidget()->Show();
#else
  if (ContextualTasksBridge* bridge =
          ContextualTasksBridge::From(browser_window_)) {
    bridge->ShowPageInfo(contents);
  }
#endif
}

#if !BUILDFLAG(IS_ANDROID)
views::BubbleAnchor
ContextualTasksSidePanelCoordinator::GetSuperGButtonAnchor() {
  content::WebContents* webui_contents =
      contextual_tasks_panel_host_
          ? contextual_tasks_panel_host_->GetToolbarWebContents()
          : nullptr;
  if (!webui_contents) {
    return views::BubbleAnchor();
  }

  auto handler = ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
      webui_contents->GetPrimaryMainFrame());
  if (!handler) {
    return views::BubbleAnchor();
  }

  ui::TrackedElement* anchor_element =
      ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          kContextualTasksSuperGButtonElementId, handler->context());
  if (!anchor_element) {
    return views::BubbleAnchor();
  }

  return views::BubbleAnchor(anchor_element);
}
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
void ContextualTasksSidePanelCoordinator::OnSeeExtensionsClicked() {
  content::WebContents* contents = GetActiveWebContents();
  if (!contents) {
    return;
  }
  if (!extensions_container_) {
    // `base::Unretained` is safe: `extensions_container_` is owned by `this`
    // and therefore cannot outlive it.
    extensions_container_ =
        std::make_unique<ContextualTasksExtensionsContainer>(
            browser_window_, contents,
            base::BindRepeating(
                &ContextualTasksSidePanelCoordinator::GetSuperGButtonAnchor,
                base::Unretained(this)));
  } else {
    extensions_container_->SetWebContents(contents);
  }
  extensions_container_->ShowExtensionsMenu(base::BindRepeating(
      [](base::WeakPtr<ContextualTasksSidePanelCoordinator> self) {
        if (!self) {
          return;
        }
        // `page_info_bubble_suppressor_` treats a closing widget as still
        // showing until async destruction runs (so focus-loss blur does not
        // accidentally reopen bubbles). Finish closing the previous Page Info
        // widget synchronously so returning via the back button is not
        // suppressed.
        if (views::Widget* widget =
                self->page_info_bubble_suppressor_.GetWidget();
            widget && widget->IsClosed()) {
          widget->CloseNow();
        }
        self->ShowPageInfoBubble(/*is_pointer_interaction=*/false);
      },
      weak_ptr_factory_.GetWeakPtr()));
}
#endif

void ContextualTasksSidePanelCoordinator::OnLogoPointerDown() {
#if !BUILDFLAG(IS_ANDROID)
  if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }

  page_info_bubble_suppressor_.OnMousePressed();
#endif
}

void ContextualTasksSidePanelCoordinator::
    MaybeRefreshWebContentsForDarkModeChange() {
  if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }

  Profile* profile = browser_window_->GetProfile();
  const bool dark_mode = contextual_tasks::ShouldUseDarkModeForProfile(profile);
  if (dark_mode == is_dark_mode_) {
    return;
  }
  is_dark_mode_ = dark_mode;

  std::vector<base::WeakPtr<content::WebContents>> web_contents_to_refresh;
  web_contents_to_refresh.reserve(task_id_to_web_contents_cache_.size());
  for (auto& [task_id, cache_item] : task_id_to_web_contents_cache_) {
    if (cache_item && cache_item->web_contents) {
      web_contents_to_refresh.push_back(cache_item->web_contents->GetWeakPtr());
    }
  }

  for (const base::WeakPtr<content::WebContents>& weak_wc :
       web_contents_to_refresh) {
    content::WebContents* wc = weak_wc.get();
    if (!wc) {
      continue;
    }
    RefreshWebContentsUrlForDarkMode(wc);
#if !BUILDFLAG(IS_ANDROID)
    if (weak_wc) {
      ContextualTasksWebView::ConfigureWebContentsBackground(weak_wc.get(),
                                                             profile);
    }
#endif
  }
}

std::string_view GetEntryPointMetricVariant(
    omnibox::ChromeAimEntryPoint entry_point,
    ContextualTasksPanelController::EntrySource entry_source) {
  switch (entry_point) {
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_COBROWSE_OMNIBOX_CONTEXTUAL_SUGGESTION:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_COBROWSE_OMNIBOX_POPUP_BUTTON:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_OMNIBOX_KEYWORD_ENTRY_POINT:
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_OMNIBOX_EVERYWHERE:
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COMPOSEBOX_EVERYWHERE:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_SRP_OMNIBOX_COMPOSEBOX_ENTRY_POINT:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_OTHER_OMNIBOX_COMPOSEBOX_ENTRY_POINT:
      return "Omnibox";
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON:
      return "PermanentToolbarButton";
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_TOOLBAR_BUTTON:
      return "EphemeralToolbarButton";
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT:
      return "LensOverlay";
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE:
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE:
    case omnibox::ChromeAimEntryPoint::
        DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP:
      return "AskGoogle";
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_AIO_LINK:
      return "AioToCobr";
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_ABA_ONRAMP_IPH:
      return "AbaOnRamp";
    case omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_CONTEXTUAL_CUE:
      return "ContextualCue";
    default:
      break;
  }

  // Opens that don't carry a specific `entry_point` (e.g. the ephemeral toolbar
  // button, or a link click from full tab AI Mode) are bucketed by the coarser
  // `entry_source`.
  using EntrySource = ContextualTasksPanelController::EntrySource;
  switch (entry_source) {
    case EntrySource::kLensOverlay:
      return "LensOverlay";
    case EntrySource::kAiModeLinkClick:
      return "AiModeLinkClick";
    case EntrySource::kAioToCobr:
      return "AioToCobr";
    case EntrySource::kAskGoogle:
      return "AskGoogle";
    case EntrySource::kEphemeralToolbarButton:
      return "EphemeralToolbarButton";
    case EntrySource::kPermanentToolbarButton:
      return "PermanentToolbarButton";
    case EntrySource::kAbaOnRamp:
      return "AbaOnRamp";
    case EntrySource::kOther:
      return "Other";
  }
  NOTREACHED();
}

}  // namespace contextual_tasks
