// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/web_applications/web_app_launch_process.h"

#include "base/debug/crash_logging.h"
#include "base/files/file_path.h"
#include "base/memory/values_equivalent.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/launch_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/waap/window_creation.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/share_target_utils.h"
#include "chrome/browser/ui/web_applications/web_app_launch_navigation_handle_user_data.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/intent.h"
#include "components/services/app_service/public/cpp/intent_util.h"
#include "components/webapps/browser/launch_queue/launch_queue.h"
#include "extensions/common/constants.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/scoped_display_for_new_windows.h"
#include "ui/display/types/display_constants.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#endif

namespace web_app {

namespace {

bool IsUserInitiatedLaunchSource(apps::LaunchSource source) {
  switch (source) {
    // User-initiated sources.
    case apps::LaunchSource::kFromAppListGrid:
    case apps::LaunchSource::kFromAppListGridContextMenu:
    case apps::LaunchSource::kFromAppListQuery:
    case apps::LaunchSource::kFromAppListQueryContextMenu:
    case apps::LaunchSource::kFromAppListRecommendation:
    case apps::LaunchSource::kFromParentalControls:
    case apps::LaunchSource::kFromShelf:
    case apps::LaunchSource::kFromFileManager:
    case apps::LaunchSource::kFromLink:
    case apps::LaunchSource::kFromOmnibox:
    case apps::LaunchSource::kFromKeyboard:
    case apps::LaunchSource::kFromMenu:
    case apps::LaunchSource::kFromInstalledNotification:
    case apps::LaunchSource::kFromSharesheet:
    case apps::LaunchSource::kFromReleaseNotesNotification:
    case apps::LaunchSource::kFromSmartTextContextMenu:
    case apps::LaunchSource::kFromDiscoverTabNotification:
    case apps::LaunchSource::kFromNewTabPage:
    case apps::LaunchSource::kFromIntentUrl:
    case apps::LaunchSource::kFromProtocolHandler:
    case apps::LaunchSource::kFromUrlHandler:
    case apps::LaunchSource::kFromLockScreen:
    case apps::LaunchSource::kFromAppHomePage:
    case apps::LaunchSource::kFromProfileMenu:
    case apps::LaunchSource::kFromSysTrayCalendar:
    case apps::LaunchSource::kFromInstaller:
    case apps::LaunchSource::kFromWebInstallApi:
      return true;

    // Programmatic / system sources.
    case apps::LaunchSource::kFromOsLogin:
    case apps::LaunchSource::kFromCommandLine:
    case apps::LaunchSource::kFromSparky:
    case apps::LaunchSource::kFromFirstRun:
    case apps::LaunchSource::kFromWelcomeTour:
    case apps::LaunchSource::kFromFocusMode:
    case apps::LaunchSource::kUnknown:
    case apps::LaunchSource::kFromChromeInternal:
    case apps::LaunchSource::kFromOtherApp:
    case apps::LaunchSource::kFromTest:
    case apps::LaunchSource::kFromArc:
    case apps::LaunchSource::kFromFullRestore:
    case apps::LaunchSource::kFromManagementApi:
    case apps::LaunchSource::kFromKiosk:
    case apps::LaunchSource::kFromBackgroundMode:
    case apps::LaunchSource::kFromReparenting:
    case apps::LaunchSource::kFromNavigationCapturing:
    case apps::LaunchSource::kFromMigration:
      return false;
  }
  NOTREACHED();
}

// Returns the most recently activated tabbed (TYPE_NORMAL) browser for
// `profile`, filtered by `display_id` when it is not kInvalidDisplayId.
// Browsers scheduled for deletion are excluded.
BrowserWindowInterface* FindTabbedBrowser(Profile* profile,
                                          int64_t display_id) {
  BrowserWindowInterface* match = nullptr;
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&match, display_id](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        if (display_id != display::kInvalidDisplayId &&
            display::Screen::Get()
                    ->GetDisplayNearestWindow(
                        browser->GetWindow()->GetNativeWindow())
                    .id() != display_id) {
          return true;
        }
        match = browser;
        return false;  // stop iterating
      },
      BrowserCollection::Order::kActivation);
  return match;
}

std::optional<GURL> GetProtocolHandlingTranslatedUrl(
    OsIntegrationManager& os_integration_manager,
    const apps::AppLaunchParams& params) {
  if (!params.protocol_handler_launch_url.has_value()) {
    return std::nullopt;
  }

  GURL protocol_url(params.protocol_handler_launch_url.value());
  if (!protocol_url.is_valid()) {
    return std::nullopt;
  }

  std::optional<GURL> translated_url =
      os_integration_manager.TranslateProtocolUrl(params.app_id, protocol_url);

  return translated_url;
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange
enum class LaunchUrlInScopeResult {
  kInScope = 0,
  kNotInScope = 1,
  kInScopeMissingTrainingSlash = 2,
  kMaxValue = kInScopeMissingTrainingSlash
};
// LINT.ThenChange(tools/metrics/histograms/metadata/webapps/enums.xml)

}  // namespace

// static
content::WebContents* WebAppLaunchProcess::CreateAndRun(
    Profile& profile,
    WebAppRegistrar& registrar,
    OsIntegrationManager& os_integration_manager,
    const apps::AppLaunchParams& params) {
  content::WebContents* web_contents =
      WebAppLaunchProcess(profile, registrar, os_integration_manager, params)
          .Run();
  if (web_contents) {
    // A launch can reuse a pinned home tab without navigating. Request
    // revalidation even when no launch params will be delivered.
    if (auto* tab_helper = WebAppTabHelper::FromWebContents(web_contents)) {
      tab_helper->ScheduleOriginAssociationRevalidation(params.app_id);
    }
  }
  return web_contents;
}

// static
void WebAppLaunchProcess::SetOpenApplicationCallbackForTesting(
    OpenApplicationCallback callback) {
  GetOpenApplicationCallbackForTesting() = std::move(callback);  // IN-TEST
}

// static
WebAppLaunchProcess::OpenApplicationCallback&
WebAppLaunchProcess::GetOpenApplicationCallbackForTesting() {
  static base::NoDestructor<WebAppLaunchProcess::OpenApplicationCallback>
      callback;
  return *callback;
}

WebAppLaunchProcess::WebAppLaunchProcess(
    Profile& profile,
    WebAppRegistrar& registrar,
    OsIntegrationManager& os_integration_manager,
    const apps::AppLaunchParams& params)
    : profile_(profile),
      registrar_(registrar),
      os_integration_manager_(os_integration_manager),
      params_(params),
      web_app_(registrar_->GetAppById(params.app_id)) {}

content::WebContents* WebAppLaunchProcess::Run() {
  if (GetBrowserWindowCreationStatusForProfile(profile_.get()) !=
          BrowserWindowInterface::CreationStatus::kOk ||
      !registrar_->AppMatches(params_->app_id,
                              WebAppFilter::IsAppSurfaceableToUser())) {
    return nullptr;
  }

  // Place new windows on the specified display.
  std::optional<display::ScopedDisplayForNewWindows> scoped_display;
  if (params_->display_id != display::kInvalidDisplayId) {
    scoped_display.emplace(params_->display_id);
  }

  const apps::ShareTarget* share_target = MaybeGetShareTarget();
  auto [launch_url, is_file_handling] = GetLaunchUrl(share_target);

  auto web_app_scope = registrar_->GetEffectiveScope(params_->app_id);
  CHECK(web_app_scope);
  // File handling action URLs (`launch_url`) must be within the app's primary
  // scope rather than `scope_extensions`.
  LaunchUrlInScopeResult in_scope_result =
      web_app_scope->GetScopeScore(
          launch_url, {.exclude_scope_extensions = is_file_handling}) > 0
          ? LaunchUrlInScopeResult::kInScope
          : LaunchUrlInScopeResult::kNotInScope;
#if BUILDFLAG(IS_CHROMEOS)
  bool is_url_in_system_web_app_scope =
      ash::GetSystemWebAppTypeForAppId(&*profile_, params_->app_id) &&
      ash::SystemWebAppManager::Get(&*profile_)
          ->GetSystemApp(
              *ash::GetSystemWebAppTypeForAppId(&*profile_, params_->app_id)) &&
      ash::SystemWebAppManager::Get(&*profile_)
          ->GetSystemApp(
              *ash::GetSystemWebAppTypeForAppId(&*profile_, params_->app_id))
          ->IsUrlInSystemAppScope(launch_url);
  if (is_url_in_system_web_app_scope) {
    in_scope_result = LaunchUrlInScopeResult::kInScope;
  }
#endif

  if (in_scope_result == LaunchUrlInScopeResult::kNotInScope) {
    if (web_app_scope->scope().spec().back() == '/') {
      // Special case to allow urls at the root of the scope to match even if
      // they are missing the trailing slash. This allows
      // http://example.com/scope/ to contain http://example.com/scope?query
      // even though it doesn't pass a StartsWith() check.
      GURL::Replacements replacements;
      replacements.ClearQuery();
      replacements.ClearRef();
      auto launch_url_without_params_and_query =
          launch_url.ReplaceComponents(replacements).spec();
      launch_url_without_params_and_query.push_back('/');
      if (web_app_scope->scope().spec() ==
          launch_url_without_params_and_query) {
        in_scope_result = LaunchUrlInScopeResult::kInScopeMissingTrainingSlash;
      }
    }
  }
  base::UmaHistogramEnumeration("WebApp.LaunchUrlIsInScope", in_scope_result);

#if BUILDFLAG(IS_CHROMEOS)
  // System Web Apps have their own launch code path.
  std::optional<ash::SystemWebAppType> system_app_type =
      ash::GetSystemWebAppTypeForAppId(&profile_.get(), params_->app_id);
  if (system_app_type) {
    ash::BrowserDelegate* browser = LaunchSystemWebAppImpl(
        &profile_.get(), *system_app_type, launch_url, *params_);
    return browser ? browser->GetActiveWebContents() : nullptr;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // During install, shortcut urls are required to be in-scope. But some users &
  // admins create custom shortcuts to launch weirdly configured apps with
  // out-of-scope but same-origin urls. So specifically also allow same-origin
  // urls to be launched here, even if they are not in scope, except for file
  // handling launches whose action URL must be in the primary scope.
  if (in_scope_result == LaunchUrlInScopeResult::kNotInScope &&
      (is_file_handling ||
       !url::IsSameOriginWith(launch_url, web_app_scope->scope()))) {
    launch_url = registrar_->GetAppStartUrl(params_->app_id);
    // If this was a file handler launch, then it would be unexpected that a
    // file handle exists if we are resetting the URL. Thus, reset to only a
    // regular launch.
    is_file_handling = false;
  }

  BrowserWindowInterface* browser = MaybeFindBrowserForLaunch();
  bool is_new_browser = false;
  if (browser) {
    browser->GetWindow()->Activate();
  } else {
    browser = CreateBrowserForLaunch();
    if (!browser) {
      return nullptr;
    }
    is_new_browser = true;
  }
  base::WeakPtr<BrowserWindowInterface> browser_weak = browser->GetWeakPtr();
  browser->GetWindow()->Show();
  if (!browser_weak) {
    return nullptr;
  }

  ui::mojom::WindowOpenDisposition navigation_disposition =
      GetNavigationDisposition(is_new_browser);
  content::WebContents* existing_tab =
      browser->GetTabStripModel()->GetActiveWebContents();
  bool open_in_new_window =
      !existing_tab ||
      navigation_disposition != ui::mojom::WindowOpenDisposition::kCurrentTab;

  auto* const app_controller = web_app::AppBrowserController::From(browser);
  if (app_controller && app_controller->IsUrlInHomeTabScope(launch_url)) {
    // Navigations to the home tab URL in tabbed apps should happen in the home
    // tab.
    browser->GetTabStripModel()->ActivateTabAt(0);
    content::WebContents* home_tab_web_contents =
        browser->GetTabStripModel()->GetWebContentsAt(0);
    GURL previous_home_tab_url = home_tab_web_contents->GetLastCommittedURL();
    if (previous_home_tab_url == launch_url) {
      // URL is identical so no need for the navigation.
      return home_tab_web_contents;
    }
    navigation_disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  }

  webapps::LaunchParams launch_params;
  launch_params.set_app_id(web_app_->app_id());
  launch_params.set_target_url(launch_url);
  launch_params.set_paths(is_file_handling ? params_->launch_files
                                           : std::vector<base::FilePath>());
  // In the case of prevent-close, we do not navigate but instead focus the
  // existing window.
  bool app_wants_focus_existing_without_navigation =
      GetLaunchHandler().NeverNavigateExistingClients() ||
      registrar_->IsPreventCloseEnabled(params_->app_id);
  if (!open_in_new_window && app_wants_focus_existing_without_navigation) {
    auto* tab_helper = WebAppTabHelper::FromWebContents(existing_tab);
    if (tab_helper->pending_launch_app_id() == params_->app_id) {
      // This WebContents is already handling a launch for this app. It may
      // currently be out of scope but the in progress app launch will put it
      // back in scope. The new app launch params are added on here, so that
      // it can be tied to the current navigation.
      if (auto holder = tab_helper->pending_launch_params_holder()) {
        holder->SetLaunchParams(std::move(launch_params));
      }
      return existing_tab;
    }

    // `CanBeUsedForFocusExisting()` is the single definition of whether a tab
    // may be reused in place; it is shared with navigation capturing. It
    // rejects documents that committed an opaque origin (e.g. those served
    // with `Content-Security-Policy: sandbox`), which are cross-origin to the
    // app, and documents that cannot set a launch consumer. Those fall through
    // to navigating to the real target URL instead.
    if (tab_helper->CanBeUsedForFocusExisting() &&
        registrar_->IsUrlInAppExtendedScope(existing_tab->GetLastCommittedURL(),
                                            params_->app_id)) {
      // If the web contents is currently navigating then interrupt it. The
      // current page is now being used for this app launch.
      existing_tab->Stop();
      launch_params.set_started_new_navigation(false);
      launch_params.set_user_initiated(
          IsUserInitiatedLaunchSource(params_->launch_source));
      WebAppLaunchNavigationHandleUserData::DispatchLaunchParams(
          existing_tab, std::move(launch_params), params_->container,
          params_->launch_source);
      return existing_tab;
    }
  }

  const GURL& url_to_navigate =
      AppBrowserController::IsIsolatedWebApp(browser) &&
              launch_url.SchemeIsHTTPOrHTTPS() && open_in_new_window
          ? AppBrowserController::From(browser)->GetAppStartUrl()
          : launch_url;

  NavigateParams nav_params =
      share_target
          ? NavigateParamsForShareTarget(
                browser, *share_target, *params_->intent, params_->launch_files)
          : NavigateParams(browser, url_to_navigate,
                           ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  nav_params.disposition = navigation_disposition;
  // Only overwrite the initiator origin when the launch actually carries one.
  // `NavigateParamsForShareTarget()` attributes share target navigations to the
  // app itself, and share launches have no `initiator_origin`; assigning it
  // unconditionally would reset that back to std::nullopt, which makes the
  // navigation look like a user-typed URL to the network stack. See
  // crbug.com/40061291.
  if (params_->initiator_origin.has_value()) {
    nav_params.initiator_origin = params_->initiator_origin;
  }
  if (params_->initiator_origin.has_value() ||
      !params_->referrer_url.is_empty()) {
    nav_params.referrer = content::Referrer::SanitizeForRequest(
        url_to_navigate,
        content::Referrer(params_->referrer_url, params_->referrer_policy));
  } else if (!open_in_new_window) {
    nav_params.referrer = content::Referrer::SanitizeForRequest(
        url_to_navigate,
        content::Referrer(existing_tab->GetURL(),
                          network::mojom::ReferrerPolicy::kDefault));
  }

  if (!nav_params.web_app_navigation_data) {
    nav_params.web_app_navigation_data.emplace();
  }

  nav_params.web_app_navigation_data->SetLaunchParams(std::move(launch_params));
  nav_params.web_app_navigation_data->SetLaunchSource(params_->launch_source);
  Navigate(&nav_params);
  return nav_params.navigated_or_inserted_contents;
}

const apps::ShareTarget* WebAppLaunchProcess::MaybeGetShareTarget() const {
  CHECK(web_app_, base::NotFatalUntil::M162);
  bool is_share_intent = params_->intent && params_->intent->IsShareIntent();
  return is_share_intent && web_app_->share_target().has_value()
             ? &web_app_->share_target().value()
             : nullptr;
}

std::tuple<GURL, bool /*is_file_handling*/> WebAppLaunchProcess::GetLaunchUrl(
    const apps::ShareTarget* share_target) const {
  CHECK(web_app_, base::NotFatalUntil::M162);
  GURL launch_url;
  bool is_file_handling = false;
  bool is_note_taking_intent =
      params_->intent &&
      params_->intent->action == apps_util::kIntentActionCreateNote;

  if (share_target) {
    // Handle share_target launch.
    launch_url = share_target->action;
  } else if (!params_->override_url.is_empty()) {
    launch_url = params_->override_url;
    is_file_handling = !params_->launch_files.empty();
  } else if (std::optional<GURL> protocol_handler_translated_url =
                 GetProtocolHandlingTranslatedUrl(*os_integration_manager_,
                                                  *params_)) {
    // Handle protocol_handlers launch.
    launch_url = protocol_handler_translated_url.value();
  } else if (is_note_taking_intent &&
             web_app_->note_taking_new_note_url().is_valid()) {
    // Handle Create Note launch.
    launch_url = web_app_->note_taking_new_note_url();
  } else {
    // This is a default launch.
    launch_url = registrar_->GetAppLaunchUrl(params_->app_id);
  }
  CHECK(launch_url.is_valid(), base::NotFatalUntil::M162);

  return {launch_url, is_file_handling};
}

ui::mojom::WindowOpenDisposition WebAppLaunchProcess::GetNavigationDisposition(
    bool is_new_browser) const {
  // For prevent-close, we always want to focus the existing window
  if (registrar_->IsPreventCloseEnabled(params_->app_id)) {
    return ui::mojom::WindowOpenDisposition::kCurrentTab;
  }

  if (registrar_->IsTabbedWindowModeEnabled(params_->app_id)) {
    return ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  if (is_new_browser) {
    // By opening a new window we've already performed part of a "disposition",
    // the only remaining thing for Navigate() to do is navigate the new window.
    return ui::mojom::WindowOpenDisposition::kCurrentTab;
    // TODO(crbug.com/40762104): Use NEW_FOREGROUND_TAB instead of CURRENT_TAB.
    // The window has no tabs so it doesn't make sense to open the "current"
    // tab. We use it anyway because it happens to work.
    // If NEW_FOREGROUND_TAB is used the the WindowCanOpenTabs() check fails
    // when `launch_url` is out of scope for web app windows causing it to
    // open another separate browser window. It should be updated to check the
    // extended scope.
  }

  // If launch handler is routing to an existing client, we want to use the
  // existing WebContents rather than opening a new tab.
  if (GetLaunchHandler().TargetsExistingClients()) {
    return ui::mojom::WindowOpenDisposition::kCurrentTab;
  }

  // Only CURRENT_TAB and NEW_FOREGROUND_TAB dispositions are supported for web
  // app launches.
  return params_->disposition == ui::mojom::WindowOpenDisposition::kCurrentTab
             ? ui::mojom::WindowOpenDisposition::kCurrentTab
             : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
}

LaunchHandler WebAppLaunchProcess::GetLaunchHandler() const {
  CHECK(web_app_, base::NotFatalUntil::M162);
  return web_app_->launch_handler().value_or(LaunchHandler());
}

LaunchHandler::ClientMode WebAppLaunchProcess::GetLaunchClientMode() const {
  LaunchHandler launch_handler = GetLaunchHandler();
  if (launch_handler.parsed_client_mode() == LaunchHandler::ClientMode::kAuto) {
    return LaunchHandler::ClientMode::kNavigateNew;
  }
  return launch_handler.parsed_client_mode();
}

BrowserWindowInterface* WebAppLaunchProcess::MaybeFindBrowserForLaunch() const {
  if (params_->container == apps::LaunchContainer::kLaunchContainerTab) {
    // In general, when opening a web application in a tab, we want to open the
    // application in a tab in the most recently used browser window.
    // Chrome OS however prefers opening new tabs in windows on a specific
    // display, specifically the one returned by GetDisplayForNewWindows(), even
    // if no browser windows are currently open on that display (except when
    // we're specifically opening the app in the current tab, rather than a new
    // tab).
    int64_t display_id = display::kInvalidDisplayId;
#if BUILDFLAG(IS_CHROMEOS)
    if (params_->disposition != ui::mojom::WindowOpenDisposition::kCurrentTab) {
      display_id = display::Screen::Get()->GetDisplayForNewWindows().id();
    }
#endif
    return FindTabbedBrowser(&profile_.get(), display_id);
  }

  // In the case of prevent-close, we do not want to create a new browser, but
  // instead continue to find the existing browser window.
  if (registrar_->IsPreventCloseEnabled(params_->app_id)) {
    return AppBrowserController::FindForWebApp(*profile_, params_->app_id);
  }

  if (params_->disposition == ui::mojom::WindowOpenDisposition::kNewWindow) {
    return nullptr;
  }

  if (!registrar_->IsTabbedWindowModeEnabled(params_->app_id) &&
      GetLaunchClientMode() == LaunchHandler::ClientMode::kNavigateNew) {
    return nullptr;
  }

  return AppBrowserController::FindForWebApp(*profile_, params_->app_id);
}

BrowserWindowInterface* WebAppLaunchProcess::CreateBrowserForLaunch() {
  if (params_->container == apps::LaunchContainer::kLaunchContainerTab) {
    return waap::CreateBrowserWindowAndRecordCreationSource(
        BrowserWindowCreateParams(BrowserWindowInterface::TYPE_NORMAL,
                                  &profile_.get(),
                                  /*from_user_gesture=*/true),
        waap::NewWindowCreationSource::kLaunch);
  }

  BrowserWindowCreateParams browser_params = web_app::CreateParamsForApp(
      params_->app_id,
      /*is_popup=*/params_->disposition ==
          ui::mojom::WindowOpenDisposition::kNewPopup,
      /*trusted_source=*/true, /*window_bounds=*/gfx::Rect(),
      /*profile=*/&profile_.get(),
      /*user_gesture*/ true);
#if BUILDFLAG(IS_CHROMEOS)
  browser_params.restore_id = params_->restore_id;
#endif
  return CreateWebAppWindowMaybeWithHomeTab(params_->app_id,
                                            std::move(browser_params));
}

}  // namespace web_app
