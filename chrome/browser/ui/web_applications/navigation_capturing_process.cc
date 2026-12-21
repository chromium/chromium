// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/web_applications/navigation_capturing_process.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/to_string.h"
#include "base/time/clock.h"
#include "base/time/time.h"
#include "base/types/optional_util.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/initial_webui/window_creation.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/navigation_handle_user_data_forwarder.h"
#include "chrome/browser/ui/web_applications/web_app_launch_navigation_handle_user_data.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/window_management/isolated_web_apps_window_open_permission_service.h"
#include "chrome/browser/web_applications/isolated_web_apps/window_management/isolated_web_apps_window_open_permission_service_factory.h"
#include "chrome/browser/web_applications/link_capturing_features.h"
#include "chrome/browser/web_applications/navigation_capturing_metrics.h"
#include "chrome/browser/web_applications/navigation_capturing_settings.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/webapps/browser/navigation_capturing_log.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/web_contents.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace web_app {

namespace {

bool IsDispositionValidForNavigationCapturing(
    ui::mojom::WindowOpenDisposition disposition) {
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewWindow:
      return true;
    case ui::mojom::WindowOpenDisposition::kUnknown:
      // Note: App popups are handled in browser_navigator.cc
    case ui::mojom::WindowOpenDisposition::kNewPopup:
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
    case ui::mojom::WindowOpenDisposition::kSingletonTab:
    case ui::mojom::WindowOpenDisposition::kSaveToDisk:
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
    case ui::mojom::WindowOpenDisposition::kIgnoreAction:
    case ui::mojom::WindowOpenDisposition::kSwitchToTab:
    case ui::mojom::WindowOpenDisposition::kNewPictureInPicture:
    case ui::mojom::WindowOpenDisposition::kNewSplitView:
      return false;
  }
}

bool IsPageTransitionValidForNavigationCapturing(
    ui::PageTransition transition) {
  switch (ui::PageTransitionStripQualifier(transition)) {
    case ui::PAGE_TRANSITION_TYPED:
    case ui::PAGE_TRANSITION_AUTO_TOPLEVEL:
    case ui::PAGE_TRANSITION_AUTO_BOOKMARK:
    case ui::PAGE_TRANSITION_AUTO_SUBFRAME:
    case ui::PAGE_TRANSITION_MANUAL_SUBFRAME:
    case ui::PAGE_TRANSITION_GENERATED:
    case ui::PAGE_TRANSITION_RELOAD:
    case ui::PAGE_TRANSITION_KEYWORD:
    case ui::PAGE_TRANSITION_KEYWORD_GENERATED:
      return false;
    case ui::PAGE_TRANSITION_LINK:
    case ui::PAGE_TRANSITION_FORM_SUBMIT:
      break;
    default:
      NOTREACHED();
  }
  if (std::to_underlying(ui::PageTransitionGetQualifier(transition)) != 0) {
    // Qualifiers indicate that this navigation was the result of a click on a
    // forward/back button, typing in the URL bar, or client-side redirections.
    // Don't handle any of those types of navigations.
    return false;
  }
  return true;
}

content::RenderFrameHost* GetOpener(const NavigateParams& nav_params) {
  if (nav_params.opener) {
    return nav_params.opener.get();
  }
  if (nav_params.contents_to_insert) {
    return nav_params.contents_to_insert->GetOpener();
  }
  return nullptr;
}

BrowserWindowInterface* CreateNormalBrowserWindow(Profile* profile,
                                                  bool user_gesture) {
  return initial_webui::CreateBrowserWindowAndRecordCreationSource(
      BrowserWindowCreateParams(profile, user_gesture),
      initial_webui::NewWindowCreationSource::kNavigation);
}

BrowserWindowInterface* CreateWebAppWindowFromNavigationParams(
    const webapps::AppId& app_id,
    const NavigateParams& navigate_params) {
  BrowserWindowCreateParams app_browser_params = CreateParamsForApp(
      app_id, /*is_popup=*/false,
      /*trusted_source=*/true, navigate_params.window_features.bounds,
      navigate_params.initiating_profile, navigate_params.IsFromUserGesture());
  BrowserWindowInterface* created_browser =
      CreateWebAppWindowMaybeWithHomeTab(app_id, std::move(app_browser_params));
  return created_browser;
}

bool ReparentToAppBrowser(content::WebContents* old_web_contents,
                          const webapps::AppId& app_id,
                          blink::mojom::DisplayMode target_display_mode,
                          const GURL& target_url,
                          bool from_user_gesture) {
  // Isolated Web Apps do not support browser or tabbed mode.
  WebAppProvider& provider =
      CHECK_DEREF(WebAppProvider::GetForWebContents(old_web_contents));
  CHECK(!provider.registrar_unsafe().AppMatches(
      app_id,
      WebAppFilter::IsIsolatedApp() | WebAppFilter::IsIsolatedSubApp()));

  tabs::TabInterface* tab =
      tabs::TabInterface::GetFromContents(old_web_contents);
  BrowserWindowInterface* main_browser = tab->GetBrowserWindowInterface();
  BrowserWindowInterface* target_browser = nullptr;
  if (target_display_mode == blink::mojom::DisplayMode::kTabbed) {
    target_browser =
        AppBrowserController::FindForWebApp(*main_browser->GetProfile(), app_id);
    // If somehow we found a browser that doesn't have a tab strip (which
    // might be possible if the manifest updated while a window is open) or is
    // in the process of closing, don't return it to use for new tabs.
    if (!CanReparentWebContentsIntoBrowser(
            target_browser,
            target_browser && AppBrowserController::From(target_browser)
                                  ->IsUrlInHomeTabScope(target_url))) {
      target_browser = nullptr;
    }
  }
  if (!target_browser) {
    target_browser = CreateWebAppWindowMaybeWithHomeTab(
        app_id,
        CreateParamsForApp(app_id, /*is_popup=*/false, /*trusted_source=*/true,
                           gfx::Rect(), main_browser->GetProfile(),
                           from_user_gesture));
  }
  if (!target_browser) {
    return false;
  }
  CHECK(AppBrowserController::IsWebApp(target_browser));
  auto target_browser_weak = target_browser->GetWeakPtr();
  ReparentWebContentsIntoBrowserImpl(main_browser, old_web_contents,
                                     target_browser,
                                     AppBrowserController::From(target_browser)
                                         ->IsUrlInHomeTabScope(target_url));
  return !!target_browser_weak;
}

BrowserWindowInterface* FindNormalBrowser(const Profile& profile) {
  BrowserWindowInterface* normal_browser = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (CanReparentWebContentsIntoBrowser(browser) &&
            browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            browser->GetProfile() == &profile) {
          normal_browser = browser;
          return false;  // stop iterating
        }
        return true;  // continue iterating
      });
  return normal_browser;
}

bool ReparentWebContentsToTabbedBrowser(
    content::WebContents* old_web_contents,
    ui::mojom::WindowOpenDisposition disposition,
    BrowserWindowInterface* navigate_params_browser,
    bool from_user_gesture) {
  tabs::TabInterface* tab =
      tabs::TabInterface::GetFromContents(old_web_contents);
  BrowserWindowInterface* source_browser = tab->GetBrowserWindowInterface();
  CHECK(source_browser);

  // Cannot reparent contents to browser from Isolated Web App.
  // This will never be called, because redirect chain stops when it encounters
  // Isolated Web App, meaning redirection like browser -> app -> browser is not
  // possible.
  CHECK(!AppBrowserController::From(source_browser) ||
        !AppBrowserController::From(source_browser)->IsIsolatedWebApp());

  BrowserWindowInterface* existing_browser_window =
      CanReparentWebContentsIntoBrowser(navigate_params_browser) &&
              navigate_params_browser->GetType() ==
                  BrowserWindowInterface::TYPE_NORMAL
          ? navigate_params_browser
          : FindNormalBrowser(*source_browser->GetProfile());

  // Create a new browser window if the navigation was triggered via a
  // shift-click, or if there are no open tabbed browser windows at the moment.
  BrowserWindowInterface* target_browser_window =
      (disposition == ui::mojom::WindowOpenDisposition::kNewWindow ||
       !existing_browser_window)
          ? CreateNormalBrowserWindow(source_browser->GetProfile(),
                                      from_user_gesture)
          : existing_browser_window;

  if (!target_browser_window) {
    return false;
  }
  auto target_browser_weak = target_browser_window->GetWeakPtr();
  ReparentWebContentsIntoBrowserImpl(
      source_browser, old_web_contents, target_browser_window);
  return !!target_browser_weak;
}

// Record the result of navigation capturing before redirection happens or a
// network request has been made.
void RecordInitialNavigationCapturingResult(
    NavigationCapturingInitialResult result) {
  base::UmaHistogramEnumeration("Webapp.NavigationCapturing.Result", result);
}

std::optional<content::NavigationThrottle::ThrottleAction>
ReparentIfPossibleOrInitiateIsolatedWebAppLaunch(
    content::WebContents* old_web_contents,
    const webapps::AppId& app_id,
    blink::mojom::DisplayMode target_display_mode,
    const GURL& target_url,
    bool from_user_gesture) {
  CHECK(old_web_contents);
  WebAppProvider& provider =
      CHECK_DEREF(WebAppProvider::GetForWebContents(old_web_contents));
  WebAppRegistrar& registrar = provider.registrar_unsafe();

  if (registrar.AppMatches(app_id, WebAppFilter::IsIsolatedApp() |
                                       WebAppFilter::IsIsolatedSubApp())) {
    if (GetBrowserWindowCreationStatusForProfile(*provider.profile()) !=
        BrowserWindowInterface::CreationStatus::kOk) {
      return std::nullopt;
    }
    LaunchWebAppCallback callback = base::BindOnce(
        [](base::WeakPtr<content::WebContents> old_contents,
           base::WeakPtr<BrowserWindowInterface> browser,
           base::WeakPtr<content::WebContents> new_contents,
           apps::LaunchContainer container) {
          if (old_contents && new_contents) {
            old_contents->Close();
          }
        },
        old_web_contents->GetWeakPtr());
    apps::AppLaunchParams app_launch_params(
        app_id, apps::LaunchContainer::kLaunchContainerWindow,
        ui::mojom::WindowOpenDisposition::kUnknown,
        apps::LaunchSource::kFromNavigationCapturing);
    app_launch_params.override_url = target_url;
    app_launch_params.from_user_gesture = from_user_gesture;
    provider.scheduler().LaunchAppWithCustomParams(std::move(app_launch_params),
                                                   std::move(callback));
    return content::NavigationThrottle::CANCEL;
  }
  if (!ReparentToAppBrowser(old_web_contents, app_id, target_display_mode,
                            target_url, from_user_gesture)) {
    return std::nullopt;
  }
  return content::NavigationThrottle::PROCEED;
}

void LaunchIsolatedWebAppInNewWindow(web_app::WebAppProvider* provider,
                                     const webapps::AppId& app_id,
                                     const GURL& target_url,
                                     bool from_user_gesture) {
  apps::AppLaunchParams app_launch_params(
      app_id, apps::LaunchContainer::kLaunchContainerWindow,
      ui::mojom::WindowOpenDisposition::kNewWindow,
      apps::LaunchSource::kFromNavigationCapturing);
  app_launch_params.override_url = target_url;
  app_launch_params.from_user_gesture = from_user_gesture;

  provider->scheduler().LaunchAppWithCustomParams(std::move(app_launch_params),
                                                  base::DoNothing());
}

bool IsCrossIwaNavigation(
    const web_app::WebAppRegistrar& registrar,
    const NavigateParams& params,
    const webapps::AppId& iwa_id,
    const std::optional<webapps::AppId>& source_browser_app_id) {
  // Service worker `clients.openWindow()` arrives with no source browser and a
  // non-link transition, so the link-based source check below does not apply.
  // Use the initiator origin to enforce the same cross-IWA restriction.
  if (params.is_service_worker_open_window && params.initiator_origin &&
      !params.initiator_origin->IsSameOriginWith(params.url)) {
    return true;
  }

  // Any links or browser UI navigations (bookmarks, history): Cancel
  // navigations that do not originate from a browser belonging to the target
  // app's family (the app itself, its parent app, or a sibling sub-app),
  // regardless of disposition, before falling through to the
  // disposition-specific handling. With sub-apps, navigations are allowed in
  // all directions as long as both apps are in the same family.
  if ((ui::PageTransitionCoreTypeIs(params.transition,
                                    ui::PAGE_TRANSITION_LINK) ||
       ui::PageTransitionCoreTypeIs(params.transition,
                                    ui::PAGE_TRANSITION_AUTO_BOOKMARK)) &&
      (!source_browser_app_id ||
       registrar.GetParentAppId(*source_browser_app_id)
               .value_or(*source_browser_app_id) !=
           registrar.GetParentAppId(iwa_id).value_or(iwa_id))) {
    return true;
  }

  return false;
}

content::RenderFrameHost* GetMainFrameToInsert(const NavigateParams& params) {
  return params.contents_to_insert
             ? params.contents_to_insert->GetPrimaryMainFrame()
             : nullptr;
}

}  // namespace

bool HasInheritedSandboxFlags(const NavigateParams& params) {
  if (!base::FeatureList::IsEnabled(
          apps::features::kPwaNavigationCapturingRespectSandboxFlags)) {
    return false;
  }
  content::RenderFrameHost* main_frame = GetMainFrameToInsert(params);
  if (content::RenderFrameHost* opener = GetOpener(params)) {
    // With an opener, the new contents clone the opener's CSP, which can have
    // `allow-popups-to-escape-sandbox`. Thus check only the propagating flag.
    // A deferred popup keeps that flag on `main_frame` if the opener changed.
    constexpr network::mojom::WebSandboxFlags kPropagates =
        network::mojom::WebSandboxFlags::kPropagatesToAuxiliaryBrowsingContexts;
    return opener->IsSandboxed(kPropagates) ||
           (main_frame && main_frame->IsSandboxed(kPropagates));
  }
  // A noopener popup gets empty policies, so its flags come only from the
  // sandbox that the opener frame propagates.
  return main_frame &&
         main_frame->IsSandboxed(network::mojom::WebSandboxFlags::kAll);
}

bool HasInheritedSandboxFlags(content::NavigationHandle& handle) {
  return handle.SandboxFlagsInherited() !=
             network::mojom::WebSandboxFlags::kNone &&
         base::FeatureList::IsEnabled(
             apps::features::kPwaNavigationCapturingRespectSandboxFlags);
}

NavigationCapturingOverride::~NavigationCapturingOverride() = default;

// static
NavigationCapturingOverride NavigationCapturingOverride::CreateForNavigateNew(
    base::PassKey<NavigationCapturingProcess>,
    BrowserWindowInterface* browser) {
  CHECK(browser);
  return NavigationCapturingOverride(browser);
}

// static
NavigationCapturingOverride
NavigationCapturingOverride::CreateForCancelNavigation(
    base::PassKey<NavigationCapturingProcess>) {
  return NavigationCapturingOverride(/*browser=*/nullptr);
}

// static
NavigationCapturingOverride NavigationCapturingOverride::CreateForFocusExisting(
    base::PassKey<NavigationCapturingProcess>,
    content::WebContents* web_contents) {
  // TODO(crbug.com/428933391): Set result.focused_contents and propagate this
  // to NavigateParams.
  return NavigationCapturingOverride(/*browser=*/nullptr);
}

// static
NavigationCapturingOverride
NavigationCapturingOverride::CreateForNavigateExisting(
    base::PassKey<NavigationCapturingProcess>,
    BrowserWindowInterface* browser,
    int tab_index) {
  CHECK(browser->GetTabStripModel()->GetWebContentsAt(tab_index));
  return NavigationCapturingOverride(browser, tab_index);
}

NavigationCapturingOverride::NavigationCapturingOverride(
    BrowserWindowInterface* browser,
    std::optional<int> tab_index)
    : browser_(browser), tab_index_(std::move(tab_index)) {}

// static
std::unique_ptr<NavigationCapturingProcess>
NavigationCapturingProcess::MaybeHandleAppNavigation(
    const NavigateParams& params) {
  Profile* profile = params.initiating_profile;

#if BUILDFLAG(IS_CHROMEOS)
  // System Web Apps should not be going through the navigation capturing
  // process.
  const std::optional<ash::SystemWebAppType> capturing_system_app_type =
      ash::GetCapturingSystemAppForURL(profile, params.url);
  if (capturing_system_app_type.has_value()) {
    if (params.browser && GetSystemWebAppType(params.browser) ==
                              capturing_system_app_type.value()) {
      RecordInitialNavigationCapturingResult(
          NavigationCapturingInitialResult::kNotHandled);
      return nullptr;
    }
    // This process should never be called for URLS captured by system web apps
    // from a non-system-web-app browser.
    NOTREACHED();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!AreWebAppsUserInstallable(profile) ||
      GetBrowserWindowCreationStatusForProfile(*profile) !=
          BrowserWindowInterface::CreationStatus::kOk ||
      !params.url.is_valid()) {
    RecordInitialNavigationCapturingResult(
        NavigationCapturingInitialResult::kNotHandled);
    return nullptr;
  }

  web_app::WebAppProvider* provider =
      web_app::WebAppProvider::GetForWebApps(profile);
  if (!provider) {
    RecordInitialNavigationCapturingResult(
        NavigationCapturingInitialResult::kNotHandled);
    return nullptr;
  }

  auto result = base::WrapUnique(new NavigationCapturingProcess(params));
  const bool should_handle_navigations_in_app =
      result->IsNavigationCapturingEnabledForDisplayMode() ||
      params.is_service_worker_open_window ||
      content::SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
          profile, params.url);

  if (!should_handle_navigations_in_app) {
    // Don't record debug information for ALL navigations unless expensive
    // DCHECKs are enabled.
#if !EXPENSIVE_DCHECKS_ARE_ON()
    result->debug_data_.clear();
#endif
    return nullptr;
  }
  return result;
}

NavigationCapturingProcess::NavigationCapturingProcess(
    const NavigateParams& params)
    : profile_(raw_ref<Profile>::from_ptr(params.initiating_profile)),
      source_browser_app_id_(
          params.browser &&
                  web_app::AppBrowserController::IsWebApp(params.browser)
              ? std::optional(
                    web_app::AppBrowserController::From(params.browser)
                        ->app_id())
              : std::nullopt),
      source_tab_app_id_(params.source_contents
                             ? base::OptionalFromPtr(WebAppTabHelper::GetAppId(
                                   params.source_contents))
                             : std::nullopt),
      navigation_params_url_(params.url),
      disposition_(params.disposition),
      navigation_params_browser_(params.browser ? params.browser->GetWeakPtr()
                                                : nullptr),
      is_user_initiated_(params.original_user_gesture),
      from_user_gesture_(params.IsFromUserGesture()) {
  CHECK(AreWebAppsUserInstallable(&*profile_));
  CHECK(params.url.is_valid());

  WebAppProvider* provider = WebAppProvider::GetForWebApps(&*profile_);
  CHECK(provider);
  web_app::WebAppRegistrar& registrar = provider->registrar_unsafe();
  navigation_capturing_settings_ =
      NavigationCapturingSettings::Create(*profile_);

  debug_data_.Set("referrer.url", params.referrer.url.possibly_invalid_spec());
  debug_data_.Set("source_contents_url",
                  params.source_contents
                      ? params.source_contents->GetLastCommittedURL()
                            .possibly_invalid_spec()
                      : "<nullptr>");
  debug_data_.Set("navigation_params_opener", params.opener != nullptr);
  debug_data_.Set("navigation_params_contents_to_insert",
                  base::ToString(params.contents_to_insert.get()));
  debug_data_.Set("params.transition",
                  ui::PageTransitionGetCoreTransitionString(
                      ui::PageTransitionStripQualifier(params.transition)));
  debug_data_.Set(
      "params.transition.qualifiers",
      static_cast<int>(ui::PageTransitionGetQualifier(params.transition)));

  first_navigation_app_id_ =
      navigation_capturing_settings_->GetCapturingWebAppForUrl(params.url);

  if (first_navigation_app_id_) {
    CHECK(registrar.GetAppById(*first_navigation_app_id_));
    first_navigation_app_display_mode_ =
        registrar.GetAppEffectiveDisplayMode(*first_navigation_app_id_);
  }

  isolated_web_app_navigation_ =
      content::SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
          &profile_.get(), params.url);
}

NavigationCapturingProcess::~NavigationCapturingProcess() {
  // True if debug logs should be recorded to chrome://web-app-internals.
  // Normally this is only done if the navigation capturing experiment is
  // enabled and the navigation ended up being captured.
  bool record_debug_data = false;

  bool final_result_captured = launched_app_id_.has_value();

  // Navigations that focus an existing app window/tab cancel the current
  // navigation, so `launched_app_id_` is not set. We need to check the
  // initial result to account for these.
  if (initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kFocusExistingAppWindow ||
      initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kFocusExistingAppBrowserTab) {
    final_result_captured = true;
  }

  // If redirects happened, check if the final outcome was a capture.
  if (redirection_result_.has_value()) {
    switch (redirection_result_.value()) {
      case NavigationCapturingRedirectionResult::kReparentBrowserTabToApp:
      case NavigationCapturingRedirectionResult::kReparentAppToApp:
      case NavigationCapturingRedirectionResult::kAppWindowOpened:
      case NavigationCapturingRedirectionResult::kAppBrowserTabOpened:
      case NavigationCapturingRedirectionResult::kNavigateExistingAppBrowserTab:
      case NavigationCapturingRedirectionResult::kNavigateExistingAppWindow:
      case NavigationCapturingRedirectionResult::kFocusExistingAppBrowserTab:
      case NavigationCapturingRedirectionResult::kFocusExistingAppWindow:
        final_result_captured = true;
        break;
      case NavigationCapturingRedirectionResult::
          kReparentBrowserTabToBrowserTab:
      case NavigationCapturingRedirectionResult::kReparentAppToBrowserTab:
      case NavigationCapturingRedirectionResult::kSameContext:
      case NavigationCapturingRedirectionResult::kNotCapturable:
      case NavigationCapturingRedirectionResult::kNotHandled:
        break;
    }
  }

  record_debug_data = navigation_capturing_enabled_ && final_result_captured;
#if EXPENSIVE_DCHECKS_ARE_ON()
  // If expensive DCHECKs are enabled, always record debug logs to facilitate
  // debugging.
  record_debug_data = true;
#endif

  RecordInitialNavigationCapturingResult(initial_nav_handling_result_);

  if (redirection_result_.has_value()) {
    base::UmaHistogramEnumeration(
        "Webapp.NavigationCapturing.Redirection.FinalResult",
        redirection_result_.value());
  }

  if (!debug_data_.empty() && record_debug_data) {
    WebAppProvider* provider = WebAppProvider::GetForWebApps(&*profile_);
    provider->navigation_capturing_log().LogData(
        "NavigationCapturingProcess",
        base::Value(std::move(PopulateAndGetDebugData())),
        navigation_handle_id_);
  }
}

// static
void NavigationCapturingProcess::AttachToNavigationHandle(
    content::NavigationHandle& navigation_handle,
    std::unique_ptr<NavigationCapturingProcess> user_data) {
  if (!user_data->IsHandledByNavigationCapturing()) {
    return;
  }
  CHECK(!user_data->navigation_handle_);
  user_data->navigation_handle_ = &navigation_handle;
  CHECK(user_data->state_ == PipelineState::kInitialOverrideCalculated ||
        user_data->state_ == PipelineState::kAttachedToWebContents);
  user_data->state_ = PipelineState::kAttachedToNavigationHandle;
  user_data->OnAttachedToNavigationHandle();
  navigation_handle.SetUserData(UserDataKey(), std::move(user_data));
}

// static
void NavigationCapturingProcess::AttachToNextNavigationInWebContents(
    content::WebContents& web_contents,
    std::unique_ptr<NavigationCapturingProcess> user_data) {
  if (!user_data->IsHandledByNavigationCapturing()) {
    return;
  }
  CHECK_EQ(user_data->state_, PipelineState::kInitialOverrideCalculated);
  user_data->state_ = PipelineState::kAttachedToWebContents;
  // If there already is a user data with the same user data key attached to the
  // web contents, we want to overwrite that user data to make sure the newest
  // process gets attached to the next navigation. As such we don't check for
  // existing user data.
  GURL target_url = user_data->navigation_params_url_;
  web_contents.SetUserData(
      UserDataKey(),
      std::make_unique<
          NavigationHandleUserDataForwarder<NavigationCapturingProcess>>(
          web_contents, std::move(user_data), target_url));
}

std::optional<NavigationCapturingOverride>
NavigationCapturingProcess::GetInitialNavigationParamsOverride(
    const NavigateParams& params) {
  CHECK(AreWebAppsUserInstallable(&*profile_));
  CHECK(params.url.is_valid());
  CHECK_EQ(state_, PipelineState::kCreated);

  WebAppProvider* provider = WebAppProvider::GetForWebApps(&*profile_);
  CHECK(provider);
  web_app::WebAppRegistrar& registrar = provider->registrar_unsafe();

  // Only proceed as below if the navigation capturing is enabled. The flag in
  // the redirection info has to store the result of this check, so that the
  // logic in `OnWebAppNavigationAfterWebContentsCreation()` is skipped when not
  // needed.
  navigation_capturing_enabled_ = IsNavigationCapturingEnabledForDisplayMode();
  debug_data_.Set("is_service_worker_clients_open_window",
                  params.is_service_worker_open_window);

  if (isolated_web_app_navigation_) {
    return HandleIsolatedWebAppNavigation(params);
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Do not capture navigations into new or existing app windows while any
  // browser is blocked by locked state.
  if (IsAnyBrowserNavigationBlockedByLockedState()) {
    return CapturingDisabled();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  CHECK(!isolated_web_app_navigation_);
  // Handle service worker related navigations if any here.
  if (params.is_service_worker_open_window && !navigation_capturing_enabled_) {
    // See service_worker_client_utils::OpenWindow() for more details.
    CHECK(!params.browser);
    CHECK_EQ(disposition_, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
    CHECK(ui::PageTransitionCoreTypeIs(params.transition,
                                       ui::PAGE_TRANSITION_AUTO_TOPLEVEL));

    if (std::optional<webapps::AppId> app_id =
            web_app::FindInstalledAppWithUrlInScope(&profile_.get(), params.url,
                                                    /*window_only=*/true)) {
      // Ensure that it is not IWA, because navigation to https url in IWA is
      // not allowed. !navigation_capturing_enabled_ is no-op these days,
      // because it is always enabled.
      CHECK(!app_id.has_value() ||
            !(registrar.AppMatches(*app_id,
                                   WebAppFilter::IsIsolatedApp() |
                                       WebAppFilter::IsIsolatedSubApp())));
      BrowserWindowInterface* host_window =
          CreateWebAppWindowFromNavigationParams(*app_id, params);
      if (!host_window) {
        return CancelInitialNavigation(
            NavigationCapturingInitialResult::kNavigationCanceled);
      }
      return NoCapturingOverrideBrowser(host_window);
    }

    return CapturingDisabled();
  }

  // Below here handles the states outlined in
  // https://bit.ly/pwa-navigation-capturing
  if (!navigation_capturing_enabled_) {
    return CapturingDisabled();
  }
  if (params.started_from_context_menu ||
      (params.web_app_navigation_data &&
       params.web_app_navigation_data->navigation_capturing_force_off()) ||
      params.tabstrip_index != -1) {
    return CapturingDisabled();
  }
  if (!IsDispositionValidForNavigationCapturing(disposition_)) {
    return CapturingDisabled();
  }

  // The service worker clients API currently uses
  // PAGE_TRANSITION_AUTO_TOPLEVEL, which is normally considered invalid for
  // navigation capturing. Explicitly allow that.
  if (!params.is_service_worker_open_window &&
      !IsPageTransitionValidForNavigationCapturing(params.transition)) {
    return CapturingDisabled();
  }
  bool is_for_new_browser =
      params.browser && params.browser->GetTabStripModel()->count() == 0 &&
      (disposition_ == ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
       disposition_ == ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  if (is_for_new_browser) {
    // Some calls to `Navigate` populate a newly created browser in
    // `params.browser`, with no tabs. Callers can assume that browser is used,
    // so enabling capturing cause the user to see a browser with no tabs. We
    // cannot simply close it, as sometimes callers then use/reference that
    // browser. While that is likely a bug (callers should use the
    // `params.browser` to be compatible with other logic that changes the
    // browser), disable capturing in this case for now.
    return CapturingDisabled();
  }

  // Do not capture navigations whose target frame inherits sandbox flags, as
  // replacing the target WebContents or opening an app container would drop
  // those restrictions.
  if (HasInheritedSandboxFlags(params)) {
    return CapturingDisabled();
  }

  // Ensure that we proceed for a `first_navigation_app_display_mode_` to be
  // navigation captured only for the use-cases that are supported.
  if (first_navigation_app_display_mode_) {
    CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
        *first_navigation_app_display_mode_));
  }

  std::optional<ClientModeAndBrowser> client_mode_and_browser;
  if (first_navigation_app_id_) {
    client_mode_and_browser =
        GetEffectiveClientModeAndBrowser(*first_navigation_app_id_, params.url);
    debug_data_.Set(
        "first_navigation_app_effective_client_mode",
        base::ToString(client_mode_and_browser->effective_client_mode));
    CHECK(client_mode_and_browser->effective_client_mode !=
          LaunchHandler::ClientMode::kAuto);
    debug_data_.Set("first_navigation_app_host_browser",
                    client_mode_and_browser->browser
                        ? base::ToString(client_mode_and_browser->browser)
                        : "<none>");
    debug_data_.Set("first_navigation_app_host_tab",
                    client_mode_and_browser->tab_index.has_value()
                        ? base::ToString(*client_mode_and_browser->tab_index)
                        : "<none>");
  }

  // Case: Any click (user modified or non-modified) with auxiliary browsing
  // context. Only needs to be handled if it is triggered in the context of an
  // app browser.
  if (content::RenderFrameHost* opener = GetOpener(params)) {
    debug_data_.Set("is_auxiliary_browsing_context", true);
    const GURL opener_url = opener->GetLastCommittedURL();
    debug_data_.Set("opener_url", opener_url.possibly_invalid_spec());
    if (!source_browser_app_id_.has_value() ||
        !navigation_capturing_settings_
             ->ShouldAuxiliaryContextsKeepSameContainer(
                 *source_browser_app_id_, opener_url, params.url)) {
      return CapturingDisabled();
    }

    // Isolated Web Apps have Cross-Origin Opener Policy = Same Site and they
    // should never have opener relationship with any window.
    // This case won't trigger for same-origin, because navigations to
    // isolated-app:// are handled above in HandleIsolatedWebAppNavigation.
    if (registrar.AppMatches(
            *source_browser_app_id_,
            WebAppFilter::IsIsolatedApp() | WebAppFilter::IsIsolatedSubApp())) {
      return CapturingDisabled();
    }

    BrowserWindowInterface* app_window =
        CreateWebAppWindowFromNavigationParams(*source_browser_app_id_, params);
    if (!app_window) {
      return CancelInitialNavigation(
          NavigationCapturingInitialResult::kNavigationCanceled);
    }
    return AuxiliaryContextInAppWindow(app_window);
  }
  debug_data_.Set("is_auxiliary_browsing_context", false);

  // If no app controls the the target url, then there cannot be any further
  // capturing logic unless a redirect occurs.
  if (!first_navigation_app_id_) {
    return NoInitialActionRedirectionHandlingEligible();
  }

  CHECK(first_navigation_app_display_mode_);
  CHECK(client_mode_and_browser);
  const webapps::AppId& app_id = *first_navigation_app_id_;
  blink::mojom::DisplayMode app_display_mode =
      *first_navigation_app_display_mode_;
  LaunchHandler::ClientMode client_mode =
      client_mode_and_browser->effective_client_mode;
  bool is_target_iwa_with_https_url = registrar.AppMatches(
      app_id, WebAppFilter::IsIsolatedApp() | WebAppFilter::IsIsolatedSubApp());

  // Case: User-modified clicks.
  if (is_user_modified_click()) {
    // The default behavior is only modified if the source is an app browser or
    // the controlling app's display mode is 'browser'.
    if (!source_browser_app_id_.has_value() &&
        app_display_mode != DisplayMode::kBrowser) {
      return NoInitialActionRedirectionHandlingEligible();
    }
    // Case: Shift-clicks with a new top level browsing context.
    if (disposition_ == ui::mojom::WindowOpenDisposition::kNewWindow) {
      BrowserWindowInterface* app_host_window;
      if (app_display_mode == DisplayMode::kBrowser) {
        app_host_window =
            CreateNormalBrowserWindow(&*profile_, params.IsFromUserGesture());
      } else {
        if (is_target_iwa_with_https_url) {
          LaunchIsolatedWebAppInNewWindow(provider, app_id, params.url,
                                          params.IsFromUserGesture());
          return ForcedNewIwaAppContextWithScopeExtendedUrl(app_display_mode);
        }
        app_host_window =
            CreateWebAppWindowFromNavigationParams(app_id, params);
      }
      if (!app_host_window) {
        return CancelInitialNavigation(
            NavigationCapturingInitialResult::kNavigationCanceled);
      }
      return ForcedNewAppContext(app_display_mode, app_host_window);
    }

    bool is_in_source_app_with_url_in_scope =
        source_browser_app_id_
            ? registrar.IsUrlInAppScope(params.url, *source_browser_app_id_)
            : false;

    // Case: Middle clicks with a new top level browsing context.
    if (disposition_ == ui::mojom::WindowOpenDisposition::kNewBackgroundTab &&
        (app_display_mode == DisplayMode::kBrowser ||
         (app_id == source_browser_app_id_ &&
          is_in_source_app_with_url_in_scope))) {
      if (source_browser_app_id_.has_value() &&
          CanReparentWebContentsIntoBrowser(params.browser) &&
          !web_app::AppBrowserController::From(params.browser)
               ->ShouldHideNewTabButton()) {
        // Apps that support tabbed mode can open a new tab in the current app
        // browser itself.
        return ForcedNewAppContext(app_display_mode, params.browser);
      }
      BrowserWindowInterface* app_host_window;
      if (app_display_mode == DisplayMode::kBrowser) {
        // For a 'new tab' with the 'browser' requested display mode, use
        // the originating browser to ensure the new tab pops under in the
        // typical place.
        if (CanReparentWebContentsIntoBrowser(
                navigation_params_browser_.get()) &&
            navigation_params_browser_->GetType() ==
                BrowserWindowInterface::TYPE_NORMAL) {
          app_host_window = navigation_params_browser_.get();
        } else if (CanReparentWebContentsIntoBrowser(
                       client_mode_and_browser->browser.get()) &&
                   client_mode_and_browser->browser->GetType() ==
                       BrowserWindowInterface::TYPE_NORMAL) {
          app_host_window = client_mode_and_browser->browser.get();
        } else if (BrowserWindowInterface* normal_browser =
                       FindNormalBrowser(*profile_)) {
          app_host_window = normal_browser;
        } else {
          app_host_window =
              CreateNormalBrowserWindow(&*profile_, params.IsFromUserGesture());
        }
      } else {
        if (is_target_iwa_with_https_url) {
          LaunchIsolatedWebAppInNewWindow(provider, app_id, params.url,
                                          params.IsFromUserGesture());
          return ForcedNewIwaAppContextWithScopeExtendedUrl(app_display_mode);
        }

        app_host_window =
            CreateWebAppWindowFromNavigationParams(app_id, params);
      }
      if (!app_host_window) {
        return CancelInitialNavigation(
            NavigationCapturingInitialResult::kNavigationCanceled);
      }
      return ForcedNewAppContext(app_display_mode, app_host_window);
    }
    return NoInitialActionRedirectionHandlingEligible();
  }

  if (disposition_ != ui::mojom::WindowOpenDisposition::kNewForegroundTab) {
    return CapturingDisabled();
  }

  // Case: Left click, non-user-modified. Capturable.

  // Opening in non-browser-tab requires OS integration. Since os integration
  // cannot be triggered synchronously, treat this as opening in browser.
  if (registrar.GetInstallState(app_id) ==
      proto::INSTALLED_WITHOUT_OS_INTEGRATION) {
    app_display_mode = blink::mojom::DisplayMode::kBrowser;
  }

  // Prevent-close requires only focusing the existing tab, and never
  // navigating.
  if (registrar.IsPreventCloseEnabled(app_id) &&
      !registrar.IsTabbedWindowModeEnabled(app_id)) {
    client_mode = LaunchHandler::ClientMode::kFocusExisting;
  }
  debug_data_.Set("client_mode", base::ToString(client_mode));

  // Focus existing.
  if (client_mode == LaunchHandler::ClientMode::kFocusExisting) {
    CHECK(client_mode_and_browser->browser);
    CHECK(client_mode_and_browser->tab_index.has_value());
    return CapturedFocusExisting(client_mode_and_browser->browser,
                                 *client_mode_and_browser->tab_index,
                                 params.url);
  }

  // Navigate existing.
  if (client_mode == LaunchHandler::ClientMode::kNavigateExisting) {
    CHECK(client_mode_and_browser->browser);
    CHECK(client_mode_and_browser->tab_index.has_value());
    return CapturedNavigateExisting(client_mode_and_browser->browser,
                                    *client_mode_and_browser->tab_index);
  }

  // Navigate new.
  CHECK(client_mode == LaunchHandler::ClientMode::kNavigateNew);

  if (is_target_iwa_with_https_url) {
    LaunchIsolatedWebAppInNewWindow(provider, app_id, params.url,
                                    params.IsFromUserGesture());
    return CapturedNewIwaClientWithScopeExtendedUrl(app_display_mode);
  }

  BrowserWindowInterface* host_window = nullptr;
  switch (app_display_mode) {
    case blink::mojom::DisplayMode::kBrowser:
      if (client_mode_and_browser->browser) {
        host_window = client_mode_and_browser->browser;
      } else {
        host_window =
            CreateNormalBrowserWindow(&*profile_, params.IsFromUserGesture());
      }
      break;
    case blink::mojom::DisplayMode::kMinimalUi:
    case blink::mojom::DisplayMode::kStandalone:
    case blink::mojom::DisplayMode::kWindowControlsOverlay:
    case blink::mojom::DisplayMode::kUnframed:
      host_window = CreateWebAppWindowFromNavigationParams(app_id, params);
      break;
    case blink::mojom::DisplayMode::kTabbed:
      if (client_mode_and_browser->browser) {
        host_window = client_mode_and_browser->browser;
      } else {
        host_window = CreateWebAppWindowFromNavigationParams(app_id, params);
      }
      if (!host_window) {
        return CancelInitialNavigation(
            NavigationCapturingInitialResult::kNavigationCanceled);
      }
      CHECK(web_app::AppBrowserController::From(host_window));
      if (web_app::AppBrowserController::From(host_window)->has_tab_strip() &&
          web_app::AppBrowserController::From(host_window)
              ->IsUrlInHomeTabScope(params.url)) {
        return CapturedNavigateExisting(host_window, 0);
      }
      break;
    case blink::mojom::DisplayMode::kUndefined:
    case blink::mojom::DisplayMode::kPictureInPicture:
    case blink::mojom::DisplayMode::kFullscreen:
      NOTREACHED();
  }

  if (!host_window) {
    return CancelInitialNavigation(
        NavigationCapturingInitialResult::kNavigationCanceled);
  }
  return CapturedNewClient(app_display_mode, host_window);
}

std::optional<NavigationCapturingOverride>
NavigationCapturingProcess::HandleIsolatedWebAppNavigation(
    const NavigateParams& params) {
  CHECK(isolated_web_app_navigation_);
  if (!first_navigation_app_id_) {
    return CancelInitialNavigation(
        NavigationCapturingInitialResult::kNavigationCanceled);
  }

  const webapps::AppId& iwa_id = *first_navigation_app_id_;
  const DisplayMode& app_display_mode = *first_navigation_app_display_mode_;

  WebAppProvider* provider = WebAppProvider::GetForWebApps(&*profile_);
  CHECK(provider);
  web_app::WebAppRegistrar& registrar = provider->registrar_unsafe();

  if (IsCrossIwaNavigation(registrar, params, iwa_id, source_browser_app_id_)) {
    // TODO(crbug.com/424422466): Support cross-IWA navigations to start_url.
    return CancelInitialNavigation(
        NavigationCapturingInitialResult::kNavigationCanceled);
  }

  // Prefer `params.browser` if it's a compatible IWA browser.
  bool iwa_browser =
      params.browser &&
      (web_app::AppBrowserController::IsForWebApp(params.browser, iwa_id) ||
       web_app::AppBrowserController::IsForIsolatedSubApp(
           params.browser, registrar.GetParentAppId(iwa_id)));

  bool capturing_disabled = [&]() {
    switch (disposition_) {
      case ui::mojom::WindowOpenDisposition::kNewPopup:
      case ui::mojom::WindowOpenDisposition::kNewPictureInPicture:
        // App popups and picture-in-picture are handled in the switch statement
        // in `GetBrowserAndTabForDisposition()`.
        return true;
      case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
        // If the browser window does not yet have any tabs, and we are
        // attempting to add the first tab to it, allow for it to be reused.
        return iwa_browser && params.browser->GetTabStripModel()->empty();
      case ui::mojom::WindowOpenDisposition::kCurrentTab:
        return iwa_browser;
      case ui::mojom::WindowOpenDisposition::kNewWindow:
        return false;
      case ui::mojom::WindowOpenDisposition::kUnknown:
      case ui::mojom::WindowOpenDisposition::kSingletonTab:
      case ui::mojom::WindowOpenDisposition::kSaveToDisk:
      case ui::mojom::WindowOpenDisposition::kOffTheRecord:
      case ui::mojom::WindowOpenDisposition::kIgnoreAction:
      case ui::mojom::WindowOpenDisposition::kSwitchToTab:
      case ui::mojom::WindowOpenDisposition::kNewSplitView:
        // These are not supposed to be reachable with IWA URLs.
        return true;
    }
  }();

  if (capturing_disabled) {
    return CapturingDisabled();
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Cancel IWA capturing while any browser is blocked by locked state so
  // navigations cannot open or focus another IWA window, while still allowing
  // `kCurrentTab` and first-tab loads in an existing IWA browser above.
  if (IsAnyBrowserNavigationBlockedByLockedState()) {
    return CancelInitialNavigation(
        NavigationCapturingInitialResult::kNavigationCanceled);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Cancel the navigation if the new contents inherit sandbox flags:
  // - These contents can never load the app. Isolated Web Apps always send
  //   `Cross-Origin-Opener-Policy: same-origin`, and content blocks a
  //   navigation to a COOP document in a frame with inherited sandbox flags
  //   (`kCoopSandboxedIFrameCannotNavigateToCoopPage`). A new app window or
  //   tab would only show an error page.
  // - Focus-existing and navigate-existing drop the new contents and send
  //   launch params with the URL to the existing, unsandboxed app window.
  //   Launch params must not reach the app for a sandboxed initiator.
  // Popups do not get here: `kNewPopup` disables capturing above and keeps the
  // contents in an app popup. Scope-extended https URLs do not get here either:
  // `GetInitialNavigationParamsOverride()` handles them.
  if (HasInheritedSandboxFlags(params)) {
    return CancelInitialNavigation(
        NavigationCapturingInitialResult::kNavigationCanceled);
  }

  if (ui::PageTransitionCoreTypeIs(params.transition,
                                   ui::PAGE_TRANSITION_LINK) &&
      GetOpener(params)) {
    debug_data_.Set("is_auxiliary_browsing_context", true);
    BrowserWindowInterface* aux_window =
        CreateWebAppWindowFromNavigationParams(iwa_id, params);
    if (!aux_window) {
      return CancelInitialNavigation(
          NavigationCapturingInitialResult::kNavigationCanceled);
    }
    return AuxiliaryContextInAppWindow(aux_window);
  }

  // Auxiliary browsing contexts should only be openable via link transitions.
  CHECK(!GetOpener(params));
  debug_data_.Set("is_auxiliary_browsing_context", false);

  // As per https://bit.ly/pwa-navigation-capturing, user modified clicks (AKA
  // the intention to open the link in a new browsing context) should be
  // respected over the launch_handler configuration.
  if (is_user_modified_click()) {
    BrowserWindowInterface* host_window =
        CreateWebAppWindowFromNavigationParams(iwa_id, params);
    if (!host_window) {
      return CancelInitialNavigation(
          NavigationCapturingInitialResult::kNavigationCanceled);
    }
    return ForcedNewAppContext(app_display_mode, host_window);
  }

  ClientModeAndBrowser client_mode_and_browser =
      GetEffectiveClientModeAndBrowser(iwa_id, params.url);
  LaunchHandler::ClientMode client_mode =
      client_mode_and_browser.effective_client_mode;

  switch (client_mode) {
    case LaunchHandler::ClientMode::kAuto:
      NOTREACHED();
    case LaunchHandler::ClientMode::kFocusExisting:
    case LaunchHandler::ClientMode::kNavigateExisting: {
      // TODO(crbug.com/424173119): support navigate-existing for link
      // transitions / service worker windows / omnibox in IWAs.
      debug_data_.Set(
          "client_mode",
          base::ToString(LaunchHandler::ClientMode::kFocusExisting));
      return CapturedFocusExisting(client_mode_and_browser.browser,
                                   *client_mode_and_browser.tab_index,
                                   params.url);
    }
    case LaunchHandler::ClientMode::kNavigateNew: {
      debug_data_.Set("client_mode",
                      base::ToString(LaunchHandler::ClientMode::kNavigateNew));
      BrowserWindowInterface* host_window =
          CreateWebAppWindowFromNavigationParams(iwa_id, params);
      if (!host_window) {
        return CancelInitialNavigation(
            NavigationCapturingInitialResult::kNavigationCanceled);
      }
      return CapturedNewClient(app_display_mode, host_window);
    }
  }
}

void NavigationCapturingProcess::MaybeNotifyIwaTabCounterService(
    content::WebContents& web_contents,
    content::NavigationHandle* navigation_handle) {
  Profile* const profile =
      Profile::FromBrowserContext(web_contents.GetBrowserContext());
  if (!profile) {
    return;
  }

  WebAppProvider* const provider = WebAppProvider::GetForWebApps(profile);
  if (!provider) {
    return;
  }

  std::optional<webapps::AppId> iwa_opener_app_id;

  // Try to find the App ID from the opener chain.
  content::WebContents* opener =
      web_contents.GetFirstWebContentsInLiveOriginalOpenerChain();
  const webapps::AppId* app_id =
      opener ? WebAppTabHelper::GetAppId(opener) : nullptr;

  if (app_id && provider->registrar_unsafe().AppMatches(
                    *app_id, WebAppFilter::IsIsolatedApp())) {
    iwa_opener_app_id = *app_id;
  }

  // Fallback to the initiator origin.
  if (!iwa_opener_app_id) {
    if (!navigation_handle) {
      return;
    }

    const auto& initiator_origin = navigation_handle->GetInitiatorOrigin();
    if (!initiator_origin) {
      return;
    }

    iwa_opener_app_id = provider->registrar_unsafe().FindBestAppWithUrlInScope(
        initiator_origin->GetURL(), WebAppFilter::IsIsolatedApp(),
        {.scope_score_options = {.exclude_scope_extensions = true}});
  }

  // If the "iwa_opener_app_id" is still not found, then there is a chance that
  // the popup was not opened by the IWA. Exist early if that is the case.
  if (!iwa_opener_app_id) {
    return;
  }

  auto* counter_service =
      IsolatedWebAppsWindowOpenPermissionServiceFactory::GetForProfile(profile);
  if (!counter_service) {
    return;
  }

  counter_service->OnWebContentsCreated(*iwa_opener_app_id);
}

// static
void NavigationCapturingProcess::AfterWebContentsCreation(
    std::unique_ptr<NavigationCapturingProcess> process,
    content::WebContents& web_contents,
    content::NavigationHandle* navigation_handle) {
  process->MaybeNotifyIwaTabCounterService(web_contents, navigation_handle);

  if (navigation_handle) {
    AttachToNavigationHandle(*navigation_handle, std::move(process));
  } else {
    AttachToNextNavigationInWebContents(web_contents, std::move(process));
  }
}

NavigationCapturingProcess::ThrottleCheckResult
NavigationCapturingProcess::HandleRedirect() {
  CHECK(navigation_handle());
  CHECK_EQ(state_, PipelineState::kAttachedToNavigationHandle);
  navigation_handle_id_ = navigation_handle()->GetNavigationId();
  state_ = PipelineState::kFinished;

  const bool initial_force_iph_off = force_iph_off_;
  const std::optional<webapps::AppId> initial_launched_app_id =
      launched_app_id_;

  base::WeakPtr<NavigationCapturingProcess> self =
      weak_ptr_factory_.GetWeakPtr();
  RedirectDecision decision = HandleRedirectImpl();

  if (!self) {
    return decision.action;
  }

  // If we cancel the current navigation, that target window will manage its own
  // launch state. We exit early here to prevent recording duplicate launches on
  // this aborted navigation.
  if (decision.action.action() != content::NavigationThrottle::PROCEED) {
    return decision.action;
  }

  // At this point, we're allowing the redirect to proceed.
  // Only recalculate force_iph_off if the launched app ID actually changed.
  // Redirects that proceed to a launch are always "new" launches, so we only
  // force IPH off if the target app runs in a standard browser tab.
  bool force_iph_off = initial_force_iph_off;
  if (decision.launched_app_id != initial_launched_app_id) {
    force_iph_off = false;
    if (decision.launched_app_id) {
      content::WebContents* const web_contents_for_navigation =
          navigation_handle()->GetWebContents();
      WebAppProvider* provider =
          WebAppProvider::GetForWebContents(web_contents_for_navigation);
      if (provider) {
        blink::mojom::DisplayMode target_display_mode =
            provider->registrar_unsafe().GetAppEffectiveDisplayMode(
                *decision.launched_app_id);
        force_iph_off =
            (target_display_mode == blink::mojom::DisplayMode::kBrowser);
      }
    }
  }

  SetLaunchedAppIdAndUpdateLaunchParams(decision.launched_app_id,
                                        force_iph_off);
  return decision.action;
}

NavigationCapturingProcess::RedirectDecision
NavigationCapturingProcess::HandleRedirectImpl() {
  // See https://bit.ly/pwa-navigation-capturing and
  // https://bit.ly/pwa-navigation-handling-dd for more context.

  // Rules for setting the launched_app_id field for RedirectDecision
  // - `launched_app_id_`: Preserves initial launch state.
  // - `<new_app_id>`: Updates launch state to new app.
  // - `std::nullopt`: Clears launch state.

  if (GetBrowserWindowCreationStatusForProfile(*profile_) ==
      BrowserWindowInterface::CreationStatus::kErrorShuttingDown) {
    debug_data_.Set("!redirection_result", "shutting_down");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    return {content::NavigationThrottle::PROCEED, std::nullopt};
  }

  // Exit early if:
  // 1. If there were no redirects, then the only url in the redirect chain
  // should be the last url to go to.
  // 2. This is not a server side redirect.
  // 3. The navigation was started from the context menu.
  if (navigation_handle()->GetRedirectChain().size() == 1 ||
      !navigation_handle()->WasServerRedirect() ||
      (navigation_handle()->WasStartedFromContextMenu())) {
    debug_data_.Set("!redirection_result", "ineligible");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    return {content::NavigationThrottle::PROCEED, launched_app_id_};
  }
  CHECK(!isolated_web_app_navigation_)
      << "Isolated Web Apps do not support redirects.";
  const GURL& final_url = navigation_handle()->GetURL();
  debug_data_.Set("!redirection_final_url", final_url.possibly_invalid_spec());
  if (!final_url.is_valid()) {
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    return {content::NavigationThrottle::PROCEED, launched_app_id_};
  }

  // Do not handle redirections for navigations that create an auxiliary
  // browsing context, or if the app window that opened is not a part of the
  // navigation handling flow.
  if (initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kNotHandled ||
      initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kAuxiliaryContextAppWindow) {
    debug_data_.Set("!redirection_result", "auxiliary_context_or_not_handled");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    return {content::NavigationThrottle::PROCEED, launched_app_id_};
  }

  content::WebContents* const web_contents_for_navigation =
      navigation_handle()->GetWebContents();

  WebAppProvider* provider =
      WebAppProvider::GetForWebContents(web_contents_for_navigation);
  WebAppRegistrar& registrar = provider->registrar_unsafe();
  std::optional<webapps::AppId> target_app_id =
      navigation_capturing_settings_->GetCapturingWebAppForUrl(final_url);

  // "Same first navigation state" case:
  // First, we can exit early if the first navigation app id matches the target
  // app id (which includes if they are both std::nullopt), as this means we
  // already did the 'correct' navigation capturing behavior on the first
  // navigation.
  if (first_navigation_app_id_ == target_app_id) {
    debug_data_.Set("!redirection_result", "Same app.");
    redirection_result_ = NavigationCapturingRedirectionResult::kSameContext;
    return {content::NavigationThrottle::PROCEED, launched_app_id_};
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Do not reparent or focus another window on redirect if a browser entered
  // locked state after the navigation started; clear launch params since the
  // redirect left `first_navigation_app_id_`'s scope.
  if (IsAnyBrowserNavigationBlockedByLockedState()) {
    debug_data_.Set("!redirection_result", "locked_state");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    return {content::NavigationThrottle::PROCEED, std::nullopt};
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // After this point:
  // - The browsing context is a top-level browsing context.
  // - The initial navigation capturing app_id does not match the final
  //   target_app_id (and either can be std::nullopt, but not both).
  // - Navigation is only triggered as part of left, middle or shift clicks.

  bool is_source_app_matching_final_target =
      target_app_id == source_browser_app_id_;

  auto reparent_to_tabbed_browser =
      [&](NavigationCapturingRedirectionResult result,
          std::string_view debug_label) -> RedirectDecision {
    debug_data_.Set("!redirection_result", "not handled");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    auto self = weak_ptr_factory_.GetWeakPtr();
    const bool reparented = ReparentWebContentsToTabbedBrowser(
        web_contents_for_navigation, disposition_,
        navigation_params_browser_.get(), from_user_gesture_);
    if (self && reparented) {
      debug_data_.Set("!redirection_result", debug_label);
      redirection_result_ = result;
    }
    return {content::NavigationThrottle::PROCEED,
            reparented ? target_app_id : std::nullopt};
  };

  // First, handle cases where the final url is not in scope of any app. These
  // can mostly proceed as is, except for two cases where the initial navigation
  // ended up in an app window but should now be in a browser tab.
  if (!target_app_id.has_value()) {
    if (initial_nav_handling_result_ ==
            NavigationCapturingInitialResult::kForcedContextAppWindow ||
        initial_nav_handling_result_ ==
            NavigationCapturingInitialResult::kNewAppWindow) {
      return reparent_to_tabbed_browser(
          NavigationCapturingRedirectionResult::kReparentBrowserTabToBrowserTab,
          "Reparent, btab");
    } else {
      debug_data_.Set("!redirection_result", "Noop1");
      redirection_result_ = NavigationCapturingRedirectionResult::kSameContext;
    }
    return {content::NavigationThrottle::PROCEED, std::nullopt};
  }

  CHECK(registrar.GetAppById(*target_app_id));
  blink::mojom::DisplayMode target_display_mode =
      registrar.GetAppEffectiveDisplayMode(*target_app_id);
  CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
      target_display_mode));

  auto reparent_to_app = [&](NavigationCapturingRedirectionResult result,
                             std::string_view debug_label) -> RedirectDecision {
    debug_data_.Set("!redirection_result", "not handled");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotHandled;
    auto self = weak_ptr_factory_.GetWeakPtr();
    auto action = ReparentIfPossibleOrInitiateIsolatedWebAppLaunch(
        web_contents_for_navigation, *target_app_id, target_display_mode,
        final_url, from_user_gesture_);
    if (self && action) {
      debug_data_.Set("!redirection_result", debug_label);
      redirection_result_ = result;
    }
    return {action.value_or(content::NavigationThrottle::PROCEED),
            action ? target_app_id : std::nullopt};
  };

  // For the remaining cases we know that the navigation ended up in scope of a
  // target application.

  // First, handle the case where a new app container (app or browser) was
  // force-created for an app for user modified clicks. This refers to the
  // use-cases here:
  // https://bit.ly/pwa-navigation-capturing?tab=t.0#bookmark=id.ugh0e993wsl8,
  // where a new app container is made.
  if (initial_nav_handling_result_ ==
      NavigationCapturingInitialResult::kForcedContextAppWindow) {
    CHECK(source_browser_app_id_.has_value());
    CHECK(first_navigation_app_id_.has_value());
    // standalone-app -> browser-tab-app.
    if (target_display_mode == blink::mojom::DisplayMode::kBrowser) {
      return reparent_to_tabbed_browser(
          NavigationCapturingRedirectionResult::kReparentAppToBrowserTab,
          "app to btab");
    }
    // standalone-app -> standalone-app.
    CHECK(target_display_mode != blink::mojom::DisplayMode::kBrowser);
    return reparent_to_app(
        NavigationCapturingRedirectionResult::kReparentAppToApp, "app to app");
  }
  if (initial_nav_handling_result_ ==
      NavigationCapturingInitialResult::kForcedContextAppBrowserTab) {
    // browser-tab-app -> browser-tab-app.
    if (target_display_mode == blink::mojom::DisplayMode::kBrowser) {
      debug_data_.Set("!redirection_result", "N/A, btab");
      redirection_result_ = NavigationCapturingRedirectionResult::kSameContext;
      return {content::NavigationThrottle::PROCEED, *target_app_id};
    }
    // browser-tab-app -> standalone-app. This must have a source app id to
    // ensure that we cannot have a user-modified click go from a regular
    // browser tab to an app window.
    CHECK(target_display_mode != blink::mojom::DisplayMode::kBrowser);
    if (source_browser_app_id_.has_value()) {
      return reparent_to_app(
          NavigationCapturingRedirectionResult::kReparentBrowserTabToApp,
          "btab to app");
    }
  }

  // Handle the last user-modified correction, where a user-modified click from
  // an app went to the browser, but needs to be reparented back into an app.
  // See
  // https://bit.ly/pwa-navigation-capturing?tab=t.0#bookmark=id.ugh0e993wsl8
  // for more information.
  if (initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kNewTabRedirectionEligible &&
      is_user_modified_click() && source_browser_app_id_.has_value()) {
    // As per the UX direction in the doc, NEW_BACKGROUND_TAB only creates a
    // new app window for an app when coming from the same app window.
    // Otherwise, only NEW_WINDOW can create a new app window when coming from
    // an app.
    if ((disposition_ == ui::mojom::WindowOpenDisposition::kNewBackgroundTab &&
         is_source_app_matching_final_target) ||
        (disposition_ == ui::mojom::WindowOpenDisposition::kNewWindow)) {
      // browser-tab -> browser-tab-app.
      if (target_display_mode == blink::mojom::DisplayMode::kBrowser) {
        debug_data_.Set("!redirection_result", "N/A, btab");
        redirection_result_ =
            NavigationCapturingRedirectionResult::kSameContext;
        return {content::NavigationThrottle::PROCEED, *target_app_id};
      }
      // browser-tab -> standalone app
      return reparent_to_app(
          NavigationCapturingRedirectionResult::kReparentBrowserTabToApp,
          "btab to app");
    }
  }

  // All other user-modified cases should do the default thing and navigate the
  // existing container.
  if (is_user_modified_click()) {
    debug_data_.Set("!redirection_result", "N/A");
    redirection_result_ = NavigationCapturingRedirectionResult::kSameContext;
    return {content::NavigationThrottle::PROCEED, std::nullopt};
  }

  ClientModeAndBrowser client_mode_and_browser =
      GetEffectiveClientModeAndBrowser(*target_app_id, final_url);

  // After this point:
  // - The navigation is non-user-modified.
  // - This is a top-level browsing context.
  // - The first navigation app_id doesn't match the target app_id (as per "Same
  //   first navigation state" case above).

  // Handle all cases where the initial navigation was captured, and that now
  // needs to be corrected. See the table at
  // bit.ly/pwa-navigation-handling-dd?tab=t.0#bookmark=id.hnvzj4iwiviz

  // First, address the 'navigate-new' or 'browser' initial capture, where the
  // final state is also an effective 'navigate-new'.
  if (client_mode_and_browser.effective_client_mode ==
          LaunchHandler::ClientMode::kNavigateNew &&
      (initial_nav_handling_result_ ==
           NavigationCapturingInitialResult::kNewTabRedirectionEligible ||
       initial_nav_handling_result_ ==
           NavigationCapturingInitialResult::kNewAppWindow ||
       initial_nav_handling_result_ ==
           NavigationCapturingInitialResult::kNewAppBrowserTab)) {
    // Handle all cases that result in a standalone app.
    // (browser tab, browser-tab-app, or standalone-app -> standalone-app)
    if (target_display_mode != blink::mojom::DisplayMode::kBrowser) {
      return reparent_to_app(
          NavigationCapturingRedirectionResult::kAppWindowOpened, "app");
    }
    // Handle all cases that result in a browser-tab-app.
    // (browser tab, browser-tab-app, or standalone-app -> browser-tab-app)
    CHECK(target_display_mode == blink::mojom::DisplayMode::kBrowser);
    if (initial_nav_handling_result_ ==
        NavigationCapturingInitialResult::kNewAppWindow) {
      return reparent_to_tabbed_browser(
          NavigationCapturingRedirectionResult::kAppBrowserTabOpened, "btab");
    }
    return {content::NavigationThrottle::PROCEED, *target_app_id};
  }

  // Only proceed from now on if the final app can be capturable depending on
  // the result of the initial navigation handling. This involves only 2
  // use-cases, where the intermediary result is either a browser tab, or an app
  // window that opened as a result of a capturable navigation.
  bool final_navigation_can_be_capturable =
      InitialResultWasCaptured() ||
      initial_nav_handling_result_ ==
          NavigationCapturingInitialResult::kNewTabRedirectionEligible;
  if (!final_navigation_can_be_capturable) {
    debug_data_.Set("!redirection_result", "N/A, not capturable");
    redirection_result_ = NavigationCapturingRedirectionResult::kNotCapturable;
    return {content::NavigationThrottle::PROCEED, std::nullopt};
  }

  // Handle the use-case where the target_app_id has a launch handling mode of
  // kFocusExisting or kNavigateExisting. In both cases this navigation gets
  // aborted, and in some cases the web contents being navigated gets closed.
  if (client_mode_and_browser.effective_client_mode ==
          LaunchHandler::ClientMode::kFocusExisting ||
      client_mode_and_browser.effective_client_mode ==
          LaunchHandler::ClientMode::kNavigateExisting) {
    CHECK(client_mode_and_browser.browser);
    CHECK(client_mode_and_browser.tab_index.has_value());
    CHECK_NE(*client_mode_and_browser.tab_index, -1);

    FocusAppContainer(client_mode_and_browser.browser,
                      *client_mode_and_browser.tab_index);

    content::WebContents* pre_existing_contents =
        client_mode_and_browser.browser->GetTabStripModel()->GetWebContentsAt(
            *client_mode_and_browser.tab_index);
    CHECK(pre_existing_contents);
    CHECK_NE(pre_existing_contents, web_contents_for_navigation);

    bool is_web_app_browser =
        AppBrowserController::IsWebApp(client_mode_and_browser.browser);

    if (client_mode_and_browser.effective_client_mode ==
        LaunchHandler::ClientMode::kNavigateExisting) {
      content::OpenURLParams params =
          content::OpenURLParams::FromNavigationHandle(navigation_handle());

      // Reset the frame_tree_node_id to make sure we're navigating the main
      // frame in the target web contents.
      params.frame_tree_node_id = {};

      pre_existing_contents->OpenURL(
          params,
          base::BindOnce(
              [](const webapps::AppId& target_app_id,
                 base::TimeTicks time_navigation_started,
                 content::NavigationHandle& navigation_handle) {
                auto* navigation_handle_user_data =
                    WebAppLaunchNavigationHandleUserData::
                        GetOrCreateForNavigationHandle(navigation_handle);
                navigation_handle_user_data->SetLaunchParamsMetadata(
                    target_app_id, navigation_handle.GetURL(),
                    time_navigation_started);
                navigation_handle_user_data->set_is_navigation_capturing(true);
              },
              *target_app_id, time_navigation_started_));
      debug_data_.Set("!redirection_result", "cancel, navigate-existing");
      redirection_result_ =
          is_web_app_browser
              ? NavigationCapturingRedirectionResult::kNavigateExistingAppWindow
              : NavigationCapturingRedirectionResult::
                    kNavigateExistingAppBrowserTab;
    } else {
      // Perform post navigation operations, like recording app launch metrics,
      // or showing the navigation capturing IPH.
      CHECK(!time_navigation_started_.is_null());
      webapps::LaunchParams launch_params;
      launch_params.set_app_id(*target_app_id);
      launch_params.set_target_url(final_url);
      launch_params.set_time_navigation_started_for_enqueue(
          time_navigation_started_);
      launch_params.set_user_initiated(is_user_initiated_);
      WebAppLaunchNavigationHandleUserData::DispatchLaunchParams(
          pre_existing_contents, std::move(launch_params),
          apps::LaunchContainer::kLaunchContainerWindow,
          apps::LaunchSource::kFromNavigationCapturing);
      MaybeShowNavigationCaptureIph(*target_app_id, &*profile_,
                                    client_mode_and_browser.browser);
      RecordNavigationCapturingDisplayModeMetrics(
          *target_app_id, pre_existing_contents, !is_web_app_browser);
      debug_data_.Set("!redirection_result", "cancel, focus-existing");
      redirection_result_ =
          is_web_app_browser
              ? NavigationCapturingRedirectionResult::kFocusExistingAppWindow
              : NavigationCapturingRedirectionResult::
                    kFocusExistingAppBrowserTab;
    }

    // Close the old tab or app window, if it was created as part of the current
    // navigation to mimic the behavior where the redirected url matches an
    // outcome without redirection. Any residual app windows or tabs that were
    // there before the current navigation started shouldn't be closed.
    if (initial_nav_handling_result_ ==
            NavigationCapturingInitialResult::kNewAppWindow ||
        initial_nav_handling_result_ ==
            NavigationCapturingInitialResult::kNewAppBrowserTab ||
        initial_nav_handling_result_ ==
            NavigationCapturingInitialResult::kNewTabRedirectionEligible) {
      debug_data_.Set("redirection_closed_page", true);
      web_contents_for_navigation->ClosePage();
    }
    return {content::NavigationThrottle::CANCEL, target_app_id};
  }

  debug_data_.Set("!redirection_result", "Noop2");
  redirection_result_ = NavigationCapturingRedirectionResult::kSameContext;
  return {content::NavigationThrottle::PROCEED, std::nullopt};
}

void NavigationCapturingProcess::OnAttachedToNavigationHandle() {
  CHECK(navigation_handle());
  CHECK(IsHandledByNavigationCapturing());
  if (!launched_app_id_) {
    return;
  }

  auto* navigation_handle_user_data =
      WebAppLaunchNavigationHandleUserData::GetOrCreateForNavigationHandle(
          *navigation_handle());
  if (initial_nav_handling_result_ !=
      NavigationCapturingInitialResult::kAuxiliaryContextAppWindow) {
    // Omit launch params for auxiliary context - this isn't really a launch,
    // but an extension of an existing app.
    navigation_handle_user_data->SetLaunchParamsMetadata(
        *launched_app_id_, navigation_handle()->GetURL(),
        time_navigation_started_);
  }
  navigation_handle_user_data->set_force_iph_off(force_iph_off_ ||
                                                 isolated_web_app_navigation_);
  navigation_handle_user_data->set_is_navigation_capturing(true);
}

bool NavigationCapturingProcess::IsNavigationCapturingEnabledForDisplayMode() {
  return !first_navigation_app_display_mode_ ||
         WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
             *first_navigation_app_display_mode_);
}

NavigationCapturingProcess::ClientModeAndBrowser
NavigationCapturingProcess::GetEffectiveClientModeAndBrowser(
    const webapps::AppId& app_id,
    const GURL& target_url) {
  WebAppProvider* provider = WebAppProvider::GetForWebApps(&*profile_);
  CHECK(provider);
  web_app::WebAppRegistrar& registrar = provider->registrar_unsafe();

  ClientModeAndBrowser result;
  result.effective_client_mode = registrar.GetAppById(app_id)
                                     ->launch_handler()
                                     .value_or(LaunchHandler())
                                     .parsed_client_mode();
  if (result.effective_client_mode == LaunchHandler::ClientMode::kAuto) {
    result.effective_client_mode = LaunchHandler::ClientMode::kNavigateNew;
  }

  blink::mojom::DisplayMode requested_display_mode =
      registrar.GetAppEffectiveDisplayMode(app_id);

  // Opening in non-browser-tab requires OS integration. Since os integration
  // cannot be triggered synchronously, treat this as opening in browser.
  if (registrar.GetInstallState(app_id) ==
      proto::INSTALLED_WITHOUT_OS_INTEGRATION) {
    requested_display_mode = blink::mojom::DisplayMode::kBrowser;
  }

  // If the developer has an in-scope link that opens a new top level browsing
  // in their own page, then force the client mode to be navigate-new. To
  // detect this, we consider both the app_id that controls the referrer url
  // as well as the app id of the tab that initiated the navigation.
  if (source_tab_app_id_ == app_id) {
    result.effective_client_mode = LaunchHandler::ClientMode::kNavigateNew;
  }

  // Since it is not possible to navigate http urls inside of isolated web app
  // window, navigate-existing is effectively focus-existing.
  if ((registrar.AppMatches(app_id, WebAppFilter::IsIsolatedApp() |
                                        WebAppFilter::IsIsolatedSubApp())) &&
      target_url.SchemeIsHTTPOrHTTPS() &&
      result.effective_client_mode ==
          LaunchHandler::ClientMode::kNavigateExisting) {
    result.effective_client_mode = LaunchHandler::ClientMode::kFocusExisting;
  }

  if (result.effective_client_mode ==
          LaunchHandler::ClientMode::kNavigateExisting ||
      result.effective_client_mode ==
          LaunchHandler::ClientMode::kFocusExisting) {
    bool for_focus_existing = result.effective_client_mode ==
                              LaunchHandler::ClientMode::kFocusExisting;
    // For navigate and focus existing find an existing tab for this app,
    // depending on the display mode requested.
    std::optional<AppBrowserController::BrowserAndTabIndex> existing_app_host;
    switch (requested_display_mode) {
      case blink::mojom::DisplayMode::kUndefined:
      case blink::mojom::DisplayMode::kBrowser:
        // If a populated browser exists with an applicable tab for
        // focus-existing or navigate-existing, use that instead of a another
        // existing browser. Note: This could mean that the provided browser is
        // not a 'normal' and could be an app browser. It seems fine to
        // respect this.
        if (navigation_params_browser_ &&
            !IsBrowserClosing(navigation_params_browser_.get()) &&
            (navigation_params_browser_->GetType() ==
                 BrowserWindowInterface::Type::TYPE_NORMAL ||
             (navigation_params_browser_->GetType() ==
                  BrowserWindowInterface::Type::TYPE_APP &&
              AppBrowserController::IsForWebApp(
                  navigation_params_browser_.get(), app_id)))) {
          std::optional<int> tab_index =
              AppBrowserController::FindTabIndexForApp(
                  navigation_params_browser_.get(), app_id, for_focus_existing);
          if (tab_index.has_value()) {
            existing_app_host = {.browser = navigation_params_browser_.get(),
                                 .tab_index = *tab_index};
            break;
          }
        }
        existing_app_host =
            AppBrowserController::FindTopLevelBrowsingContextForWebApp(
                *profile_, app_id, /*for_app_browser=*/false,
                for_focus_existing);
        break;
      case blink::mojom::DisplayMode::kMinimalUi:
      case blink::mojom::DisplayMode::kStandalone:
      case blink::mojom::DisplayMode::kWindowControlsOverlay:
      case blink::mojom::DisplayMode::kUnframed:
      case blink::mojom::DisplayMode::kTabbed: {
        // First try to choose an existing app host based on whether the
        // params.browser is populated and belongs to the same `app_id`.
        // If that is not found, start looking into all active app browsers.
        if (navigation_params_browser_ &&
            !IsBrowserClosing(navigation_params_browser_.get()) &&
            navigation_params_browser_->GetType() ==
                BrowserWindowInterface::Type::TYPE_APP &&
            AppBrowserController::IsForWebApp(navigation_params_browser_.get(),
                                              app_id)) {
          std::optional<int> tab_index =
              AppBrowserController::FindTabIndexForApp(
                  navigation_params_browser_.get(), app_id, for_focus_existing);
          if (tab_index.has_value()) {
            existing_app_host = {.browser = navigation_params_browser_.get(),
                                 .tab_index = *tab_index};
            break;
          }
        }

        using HomeTabScope = AppBrowserController::HomeTabScope;
        HomeTabScope home_tab_scope = HomeTabScope::kDontCare;
        if (requested_display_mode == blink::mojom::DisplayMode::kTabbed &&
            result.effective_client_mode ==
                LaunchHandler::ClientMode::kNavigateExisting) {
          home_tab_scope = registrar.IsUrlInHomeTabScope(target_url, app_id)
                               ? HomeTabScope::kInScope
                               : HomeTabScope::kOutOfScope;
        }
        existing_app_host =
            AppBrowserController::FindTopLevelBrowsingContextForWebApp(
                *profile_, app_id, /*for_app_browser=*/true, for_focus_existing,
                home_tab_scope);
        // If no app tab was found, fall back to looking for a regular browser
        // tab.
        if (!existing_app_host) {
          existing_app_host =
              AppBrowserController::FindTopLevelBrowsingContextForWebApp(
                  *profile_, app_id, /*for_app_browser=*/false,
                  for_focus_existing);
        }
        break;
      }
      case blink::mojom::DisplayMode::kFullscreen:
      case blink::mojom::DisplayMode::kPictureInPicture:
        NOTREACHED();
    }

    if (existing_app_host.has_value()) {
      CHECK(existing_app_host->browser);
      CHECK_NE(existing_app_host->tab_index, -1);
      result.browser = existing_app_host->browser;
      result.tab_index = existing_app_host->tab_index;
      return result;
    }
    // If no tab was found to focus or navigate, we'll need to open and
    // navigate a new tab instead.
    result.effective_client_mode = LaunchHandler::ClientMode::kNavigateNew;
  }

  CHECK_EQ(result.effective_client_mode,
           LaunchHandler::ClientMode::kNavigateNew);
  result.tab_index = std::nullopt;
  switch (requested_display_mode) {
    case blink::mojom::DisplayMode::kUndefined:
    case blink::mojom::DisplayMode::kBrowser:
      // For kBrowser apps, an explicitly specific browser to navigate in
      // should override what browser we might otherwise use for the profile.
      if (CanReparentWebContentsIntoBrowser(navigation_params_browser_.get()) &&
          navigation_params_browser_->GetType() ==
              BrowserWindowInterface::Type::TYPE_NORMAL) {
        result.browser = navigation_params_browser_.get();
      } else {
        result.browser = FindNormalBrowser(*profile_);
      }
      break;
    case blink::mojom::DisplayMode::kMinimalUi:
    case blink::mojom::DisplayMode::kStandalone:
    case blink::mojom::DisplayMode::kWindowControlsOverlay:
    case blink::mojom::DisplayMode::kUnframed:
      // Non-tabbed standalone modes do not support opening a new tab in an
      // existing browser. So never return a browser in this case.
      break;
    case blink::mojom::DisplayMode::kTabbed: {
      // TODO(crbug.com/403587716): Add tests for this case. Test should mimic
      // opening two app windows and prioritizing the one that gets passed in
      // NavigateParams.
      if (CanReparentWebContentsIntoBrowser(navigation_params_browser_.get()) &&
          AppBrowserController::IsForWebApp(navigation_params_browser_.get(),
                                            app_id)) {
        result.browser = navigation_params_browser_.get();
        break;
      }
      BrowserWindowInterface* browser_for_web_app =
          AppBrowserController::FindForWebApp(*profile_, app_id);
      if (CanReparentWebContentsIntoBrowser(browser_for_web_app)) {
        result.browser = browser_for_web_app;
      }
      break;
    }
    case blink::mojom::DisplayMode::kFullscreen:
    case blink::mojom::DisplayMode::kPictureInPicture:
      NOTREACHED();
  }

  return result;
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CapturingDisabled() {
  // Don't record debug information for ALL navigations unless expensive DCHECKs
  // are enabled.
#if EXPENSIVE_DCHECKS_ARE_ON()
  debug_data_.Set("!result", "capturing disabled");
#else
  debug_data_.clear();
#endif
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  initial_nav_handling_result_ = NavigationCapturingInitialResult::kNotHandled;
  return std::nullopt;
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CancelInitialNavigation(
    NavigationCapturingInitialResult result) {
  debug_data_.Set("!result", "cancel navigation");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  initial_nav_handling_result_ = result;
  return NavigationCapturingOverride::CreateForCancelNavigation(
      base::PassKey<NavigationCapturingProcess>());
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::NoCapturingOverrideBrowser(
    BrowserWindowInterface* browser) {
  CHECK(CanReparentWebContentsIntoBrowser(browser));
  debug_data_.Set("!result", "no capturing, override browser");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  initial_nav_handling_result_ =
      NavigationCapturingInitialResult::kOverrideBrowser;
  return NavigationCapturingOverride::CreateForNavigateNew(
      base::PassKey<NavigationCapturingProcess>(), browser);
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::AuxiliaryContextInAppWindow(
    BrowserWindowInterface* app_browser) {
  CHECK(CanReparentWebContentsIntoBrowser(app_browser));
  CHECK(web_app::AppBrowserController::From(app_browser));
  initial_nav_handling_result_ =
      NavigationCapturingInitialResult::kAuxiliaryContextAppWindow;
  if (first_navigation_app_id_.has_value()) {
    SetLaunchedAppIdAndUpdateLaunchParams(*first_navigation_app_id_);
  }
  debug_data_.Set("!result", "auxiliary context in app window");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  return NavigationCapturingOverride::CreateForNavigateNew(
      base::PassKey<NavigationCapturingProcess>(), app_browser);
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::NoInitialActionRedirectionHandlingEligible() {
  initial_nav_handling_result_ =
      NavigationCapturingInitialResult::kNewTabRedirectionEligible;
  // We do not clear debug_data_ here to preserve logs if this navigation
  // redirects to a capturable app. The destructor will handle filtering out
  // logs for navigations that were not captured.
#if EXPENSIVE_DCHECKS_ARE_ON()
  debug_data_.Set("!result",
                  "no initial action, redirection handling eligible");
#endif
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  return std::nullopt;
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::ForcedNewAppContext(
    blink::mojom::DisplayMode app_display_mode,
    BrowserWindowInterface* host_browser) {
  CHECK(CanReparentWebContentsIntoBrowser(host_browser));
  CHECK(first_navigation_app_id_.has_value());
  CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
      app_display_mode));
  CHECK((app_display_mode != blink::mojom::DisplayMode::kBrowser) ==
        (!!web_app::AppBrowserController::From(host_browser)));
  CHECK(disposition_ == ui::mojom::WindowOpenDisposition::kNewBackgroundTab ||
        disposition_ == ui::mojom::WindowOpenDisposition::kNewWindow);
  CHECK(is_user_modified_click());
  initial_nav_handling_result_ =
      app_display_mode == DisplayMode::kBrowser
          ? NavigationCapturingInitialResult::kForcedContextAppBrowserTab
          : NavigationCapturingInitialResult::kForcedContextAppWindow;
  // Do not show iph when opening browser-tab-apps in a new browser tab, as
  // this matches what is 'normal' - clicking on a link opens a new browser
  // tab.
  SetLaunchedAppIdAndUpdateLaunchParams(
      *first_navigation_app_id_,
      /*force_iph_off=*/app_display_mode == DisplayMode::kBrowser);
  debug_data_.Set("!result", "forced new app context");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  return NavigationCapturingOverride::CreateForNavigateNew(
      base::PassKey<NavigationCapturingProcess>(), host_browser);
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::ForcedNewIwaAppContextWithScopeExtendedUrl(
    blink::mojom::DisplayMode app_display_mode) {
  CHECK(first_navigation_app_id_.has_value());
  CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
      app_display_mode));
  CHECK(app_display_mode != blink::mojom::DisplayMode::kBrowser);
  CHECK(disposition_ == ui::mojom::WindowOpenDisposition::kNewBackgroundTab ||
        disposition_ == ui::mojom::WindowOpenDisposition::kNewWindow);
  CHECK(is_user_modified_click());
  initial_nav_handling_result_ =
      NavigationCapturingInitialResult::kForcedContextAppWindow;
  // Do not show iph when opening browser-tab-apps in a new browser tab, as
  // this matches what is 'normal' - clicking on a link opens a new browser
  // tab.
  debug_data_.Set("!result.launched_app_id", *first_navigation_app_id_);
  debug_data_.Set("!result.force_iph_off", false);
  debug_data_.Set("!result", "forced new app context");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;

  return NavigationCapturingOverride::CreateForCancelNavigation(
      base::PassKey<NavigationCapturingProcess>());
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CapturedNewClient(
    blink::mojom::DisplayMode app_display_mode,
    BrowserWindowInterface* host_browser) {
  CHECK(CanReparentWebContentsIntoBrowser(host_browser));
  SCOPED_CRASH_KEY_STRING1024("crbug396028223", "app_display_mode",
                              base::ToString((app_display_mode)));
  SCOPED_CRASH_KEY_STRING1024(
      "crbug396028223", "contains_app_controller",
      base::ToString((!!web_app::AppBrowserController::From(host_browser))));

  debug_data_.Set("!result", "captured new client");
  SCOPED_CRASH_KEY_STRING1024("crbug396028223", "capturing_debug_info",
                              debug_data_.DebugString());

  CHECK(first_navigation_app_id_.has_value());
  CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
      app_display_mode));
  CHECK((app_display_mode != blink::mojom::DisplayMode::kBrowser) ==
        (!!web_app::AppBrowserController::From(host_browser)));

  if (isolated_web_app_navigation_) {
    CHECK(disposition_ == ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
          disposition_ == ui::mojom::WindowOpenDisposition::kCurrentTab);
    initial_nav_handling_result_ =
        NavigationCapturingInitialResult::kNewAppWindow;
  } else {
    CHECK_EQ(disposition_, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
    initial_nav_handling_result_ =
        app_display_mode == DisplayMode::kBrowser
            ? NavigationCapturingInitialResult::kNewAppBrowserTab
            : NavigationCapturingInitialResult::kNewAppWindow;
  }
  // Do not show iph when opening browser-tab-apps in a new browser tab, as
  // this matches what is 'normal' - clicking on a link opens a new browser
  // tab.
  SetLaunchedAppIdAndUpdateLaunchParams(
      *first_navigation_app_id_,
      /*force_iph_off=*/app_display_mode == DisplayMode::kBrowser);
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  return NavigationCapturingOverride::CreateForNavigateNew(
      base::PassKey<NavigationCapturingProcess>(), host_browser);
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CapturedNewIwaClientWithScopeExtendedUrl(
    blink::mojom::DisplayMode app_display_mode) {
  CHECK(first_navigation_app_id_.has_value());
  CHECK(WebAppRegistrar::IsSupportedDisplayModeForNavigationCapture(
      app_display_mode));

  initial_nav_handling_result_ =
      NavigationCapturingInitialResult::kNewAppWindow;
  CHECK_EQ(disposition_, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  // Do not show iph when opening browser-tab-apps in a new browser tab, as
  // this matches what is 'normal' - clicking on a link opens a new browser
  // tab.
  debug_data_.Set("!result.launched_app_id", *first_navigation_app_id_);
  debug_data_.Set("!result.force_iph_off", false);
  debug_data_.Set("!result", "captured new client");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;

  return NavigationCapturingOverride::CreateForCancelNavigation(
      base::PassKey<NavigationCapturingProcess>());
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CapturedNavigateExisting(
    BrowserWindowInterface* app_browser,
    int browser_tab) {
  CHECK(first_navigation_app_id_.has_value());

  CHECK_NE(browser_tab, -1);
  if (isolated_web_app_navigation_) {
    CHECK(disposition_ == ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
          disposition_ == ui::mojom::WindowOpenDisposition::kCurrentTab);

    CHECK(AppBrowserController::IsWebApp(app_browser));
    initial_nav_handling_result_ =
        NavigationCapturingInitialResult::kNavigateExistingAppWindow;
  } else {
    CHECK_EQ(disposition_, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
    initial_nav_handling_result_ =
        AppBrowserController::IsWebApp(app_browser)
            ? NavigationCapturingInitialResult::kNavigateExistingAppWindow
            : NavigationCapturingInitialResult::kNavigateExistingAppBrowserTab;
  }
  SetLaunchedAppIdAndUpdateLaunchParams(*first_navigation_app_id_);
  debug_data_.Set("!result", "captured navigate existing");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  return NavigationCapturingOverride::CreateForNavigateExisting(
      base::PassKey<NavigationCapturingProcess>(), app_browser, browser_tab);
}

NavigationCapturingProcess::MaybeNavigationCapturingOverride
NavigationCapturingProcess::CapturedFocusExisting(
    BrowserWindowInterface* browser,
    int browser_tab,
    const GURL& url) {
  CHECK(first_navigation_app_id_.has_value());
  const auto& app_id = *first_navigation_app_id_;

  content::WebContents* contents =
      browser->GetTabStripModel()->GetWebContentsAt(browser_tab);
  CHECK(contents);
  FocusAppContainer(browser, browser_tab);

  CHECK(!time_navigation_started_.is_null());
  bool is_current_container_window = AppBrowserController::IsWebApp(browser);

  webapps::LaunchParams launch_params;
  launch_params.set_app_id(app_id);
  launch_params.set_target_url(url);
  launch_params.set_time_navigation_started_for_enqueue(
      time_navigation_started_);
  launch_params.set_user_initiated(is_user_initiated_);
  WebAppLaunchNavigationHandleUserData::DispatchLaunchParams(
      contents, std::move(launch_params),
      apps::LaunchContainer::kLaunchContainerWindow,
      apps::LaunchSource::kFromNavigationCapturing);

  MaybeShowNavigationCaptureIph(app_id, &*profile_, browser);

  RecordNavigationCapturingDisplayModeMetrics(app_id, contents,
                                              !is_current_container_window);

  debug_data_.Set("!result", "cancel navigation (focus-existing)");
  CHECK_EQ(state_, PipelineState::kCreated);
  state_ = PipelineState::kInitialOverrideCalculated;
  initial_nav_handling_result_ =
      is_current_container_window
          ? NavigationCapturingInitialResult::kFocusExistingAppWindow
          : NavigationCapturingInitialResult::kFocusExistingAppBrowserTab;
  return NavigationCapturingOverride::CreateForFocusExisting(
      base::PassKey<NavigationCapturingProcess>(), contents);
}

void NavigationCapturingProcess::SetLaunchedAppIdAndUpdateLaunchParams(
    std::optional<webapps::AppId> app_id,
    bool force_iph_off) {
  CHECK(IsHandledByNavigationCapturing());

  std::optional<GURL> launch_queue_url = [&]() -> std::optional<GURL> {
    if (!navigation_handle()) {
      return std::nullopt;
    }
    if (initial_nav_handling_result_ ==
        NavigationCapturingInitialResult::kAuxiliaryContextAppWindow) {
      // Auxiliary contexts don't set `user_data->GetLaunchParams()`.
      return std::nullopt;
    }

    auto* user_data =
        WebAppLaunchNavigationHandleUserData::GetForNavigationHandle(
            *navigation_handle());
    return user_data ? std::make_optional<GURL>(
                           user_data->GetLaunchParams().target_url())
                     : std::nullopt;
  }();

  bool navigate_params_updated_for_url =
      navigation_handle() && launch_queue_url == navigation_handle()->GetURL();

  if (launched_app_id_ == app_id && force_iph_off_ == force_iph_off &&
      navigate_params_updated_for_url) {
    return;
  }

  launched_app_id_ = app_id;
  force_iph_off_ = force_iph_off;
  debug_data_.Set("!result.launched_app_id", app_id.value_or("<none>"));
  debug_data_.Set("!result.force_iph_off", force_iph_off);
  if (!navigation_handle()) {
    return;
  }

  if (!launched_app_id_.has_value()) {
    if (WebAppLaunchNavigationHandleUserData::GetForNavigationHandle(
            *navigation_handle())) {
      WebAppLaunchNavigationHandleUserData::DeleteForNavigationHandle(
          *navigation_handle());
    }
  } else {
    OnAttachedToNavigationHandle();
  }
}

bool NavigationCapturingProcess::InitialResultWasCaptured() const {
  switch (initial_nav_handling_result_) {
    case NavigationCapturingInitialResult::kNewTabRedirectionEligible:
    case NavigationCapturingInitialResult::kForcedContextAppWindow:
    case NavigationCapturingInitialResult::kForcedContextAppBrowserTab:
    case NavigationCapturingInitialResult::kNotHandled:
    case NavigationCapturingInitialResult::kAuxiliaryContextAppWindow:
    case NavigationCapturingInitialResult::kOverrideBrowser:
    case NavigationCapturingInitialResult::kNavigationCanceled:
      return false;
    case NavigationCapturingInitialResult::kNewAppWindow:
    case NavigationCapturingInitialResult::kNewAppBrowserTab:
    case NavigationCapturingInitialResult::kNavigateExistingAppBrowserTab:
    case NavigationCapturingInitialResult::kNavigateExistingAppWindow:
    case NavigationCapturingInitialResult::kFocusExistingAppBrowserTab:
    case NavigationCapturingInitialResult::kFocusExistingAppWindow:
      return true;
    case NavigationCapturingInitialResult::kAuxiliaryContextAppBrowserTab:
      // Obsolete: nothing sets this value anymore.
      NOTREACHED();
  }
}

bool NavigationCapturingProcess::IsHandledByNavigationCapturing() const {
  switch (initial_nav_handling_result_) {
    case NavigationCapturingInitialResult::kNewTabRedirectionEligible:
    case NavigationCapturingInitialResult::kForcedContextAppWindow:
    case NavigationCapturingInitialResult::kForcedContextAppBrowserTab:
    case NavigationCapturingInitialResult::kAuxiliaryContextAppWindow:
    case NavigationCapturingInitialResult::kNewAppWindow:
    case NavigationCapturingInitialResult::kNewAppBrowserTab:
    case NavigationCapturingInitialResult::kNavigateExistingAppBrowserTab:
    case NavigationCapturingInitialResult::kNavigateExistingAppWindow:
    case NavigationCapturingInitialResult::kFocusExistingAppBrowserTab:
    case NavigationCapturingInitialResult::kFocusExistingAppWindow:
    case NavigationCapturingInitialResult::kNavigationCanceled:
      return true;
    case NavigationCapturingInitialResult::kNotHandled:
    case NavigationCapturingInitialResult::kOverrideBrowser:
      return false;
    case NavigationCapturingInitialResult::kAuxiliaryContextAppBrowserTab:
      // Obsolete: nothing sets this value anymore.
      NOTREACHED();
  }
}

base::DictValue& NavigationCapturingProcess::PopulateAndGetDebugData() {
  debug_data_.Set("!navigation_params_url",
                  navigation_params_url_.possibly_invalid_spec());
  debug_data_.Set("navigation_params_browser",
                  base::ToString(navigation_params_browser_.get()));
  debug_data_.Set("isolated_web_app_navigation", isolated_web_app_navigation_);
  debug_data_.Set("source_tab_app_id", source_tab_app_id_.value_or("<none>"));
  debug_data_.Set("disposition", base::ToString(disposition_));
  debug_data_.Set("state", base::ToString(state_));
  debug_data_.Set("initiating_profile", profile_->GetDebugName());
  debug_data_.Set("source_browser_app_id",
                  source_browser_app_id_.value_or("<none>"));
  debug_data_.Set("is_user_modified_click", is_user_modified_click());
  debug_data_.Set("first_navigation_app_id",
                  first_navigation_app_id_.value_or("<none>"));
  debug_data_.Set("first_navigation_registrar_effective_display_mode_",
                  base::ToString(first_navigation_app_display_mode_.value_or(
                      blink::mojom::DisplayMode::kUndefined)));
  return debug_data_;
}

NAVIGATION_HANDLE_USER_DATA_KEY_IMPL(NavigationCapturingProcess);

}  // namespace web_app
