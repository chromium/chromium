// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/notimplemented.h"
#include "base/trace_event/trace_event.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/background/background_contents.h"
#include "chrome/browser/background/background_contents_service.h"
#include "chrome/browser/background/background_contents_service_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/headless/headless_mode_util.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/repost_form_warning_controller.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/sessions/session_tab_helper_factory.h"
#include "chrome/browser/ui/blocked_content/chrome_popup_navigation_delegate.h"
#include "chrome/browser/ui/blocked_content/framebust_block_tab_helper.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_ui_controller/browser_ui_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_tab_params.h"
#include "chrome/browser/ui/exclusive_access/keyboard_lock_controller.h"
#include "chrome/browser/ui/exclusive_access/pointer_lock_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tab_dialogs.h"
#include "chrome/browser/ui/tab_modal_confirm_dialog.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/status_bubble_views.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/blocked_content/popup_blocker.h"
#include "components/blocked_content/popup_tracker.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/custom_handlers/protocol_handler.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/custom_handlers/register_protocol_handler_permission_request.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/headless/console_message_logger/headless_console_message_logger.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "components/paint_preview/browser/paint_preview_client.h"
#include "components/permissions/permission_request_manager.h"
#include "components/printing/browser/print_composite_client.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/window_container_type.mojom-shared.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/process_map.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest_handlers/background_info.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/common/security/protocol_handler_security_level.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "third_party/blink/public/mojom/manifest/application_context.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

#if defined(USE_AURA)
#include "chrome/browser/ui/overscroll_pref_manager.h"
#endif  // defined(USE_AURA)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/settings_window_manager_chromeos.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/types/display_constants.h"
#endif  // BUILDFLAG(IS_MAC)

DEFINE_USER_DATA(BrowserWebContentsDelegate);

namespace {

const extensions::Extension* GetExtensionForOrigin(
    Profile* profile,
    const GURL& security_origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  if (!security_origin.SchemeIs(extensions::kExtensionScheme)) {
    return nullptr;
  }

  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->enabled_extensions().GetByID(
          security_origin.GetHost());
  // TODO(crbug.com/577309116): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(extension);
  return extension;
#else
  return nullptr;
#endif
}

bool ShouldCreateBackgroundContents(Profile* profile,
                                    content::SiteInstance* source_site_instance,
                                    const GURL& opener_url,
                                    const std::string& frame_name) {
  extensions::ExtensionSystem* extension_system =
      extensions::ExtensionSystem::Get(profile);

  if (!opener_url.is_valid() || frame_name.empty() ||
      !extension_system->is_ready()) {
    return false;
  }

  // Only hosted apps have web extents, so this ensures that only hosted apps
  // can create BackgroundContents. We don't have to check for background
  // permission as that is checked in RenderMessageFilter when the CreateWindow
  // message is processed.
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)
          ->enabled_extensions()
          .GetHostedAppByURL(opener_url);
  if (!extension) {
    return false;
  }

  // No BackgroundContents allowed if BackgroundContentsService doesn't exist.
  BackgroundContentsService* service =
      BackgroundContentsServiceFactory::GetForProfile(profile);
  if (!service) {
    return false;
  }

  // Ensure that we're trying to open this from the extension's process.
  extensions::ProcessMap* process_map = extensions::ProcessMap::Get(profile);
  if (!source_site_instance->HasProcess() ||
      !process_map->Contains(extension->id(),
                             source_site_instance->GetProcess()->GetID())) {
    return false;
  }

  return true;
}

// Returns true if a window.open() split tab request (the "split" window
// feature) from `source`, with renderer-chosen `disposition`, can be honored by
// opening the new contents in a new split alongside `source`.
bool CanOpenWindowOpenSplitTab(BrowserWindowInterface& browser,
                               content::WebContents* source,
                               ui::mojom::WindowOpenDisposition disposition) {
  CHECK(base::FeatureList::IsEnabled(blink::features::kWindowOpenSplitTab));
  // The renderer's fallback disposition for a split request is NEW_POPUP if
  // "popup" was also specified, or NEW_FOREGROUND_TAB otherwise. The renderer
  // drops the request if the user's click modifiers chose the disposition, so
  // any other disposition is unexpected, and is left alone.
  if (disposition != ui::mojom::WindowOpenDisposition::kNewForegroundTab &&
      disposition != ui::mojom::WindowOpenDisposition::kNewPopup) {
    return false;
  }
  if (!source || browser.GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return false;
  }
  // Don't interrupt the user for a backgrounded actor task.
  if (actor::IsRunningBackgroundActorTask(*source)) {
    return false;
  }
  // The opener must be the active tab in this window, and must not already be
  // in a split. A request from an already-split tab falls back, rather than
  // replacing content the user placed in the other side of the split.
  TabStripModel* const tab_strip_model = browser.GetTabStripModel();
  if (tab_strip_model->GetIndexOfWebContents(source) == TabStripModel::kNoTab) {
    return false;
  }
  tabs::TabInterface* const source_tab =
      tabs::TabInterface::MaybeGetFromContents(source);
  return source_tab && source_tab == tab_strip_model->GetActiveTab() &&
         !source_tab->IsSplit();
}

BackgroundContents* CreateBackgroundContents(
    Profile* profile,
    content::SiteInstance* source_site_instance,
    content::RenderFrameHost* opener,
    const GURL& opener_url,
    bool is_new_browsing_instance,
    const std::string& frame_name,
    const GURL& target_url,
    const content::StoragePartitionConfig& partition_config,
    content::SessionStorageNamespaceHandle* session_storage_namespace) {
  BackgroundContentsService* service =
      BackgroundContentsServiceFactory::GetForProfile(profile);
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)
          ->enabled_extensions()
          .GetHostedAppByURL(opener_url);

  if (!extension) {
    return nullptr;
  }

  // Background content URLs need to be part of the extension's web extent or be
  // blank.
  if (base::FeatureList::IsEnabled(
          extensions_features::kBlockBackgroundContentsOffExtentNavigation) &&
      !target_url.is_empty() && !target_url.SchemeIs(url::kAboutScheme) &&
      !extension->web_extent().MatchesURL(target_url)) {
    return nullptr;
  }
  bool allow_js_access = extensions::BackgroundInfo::AllowJSAccess(extension);
  // Only allow a single background contents per app.
  BackgroundContents* existing =
      service->GetAppBackgroundContents(extension->id());
  if (existing) {
    // For non-scriptable background contents, ignore the request altogether,
    // Note that ShouldCreateBackgroundContents() returning true will also
    // suppress creation of the normal WebContents.
    if (!allow_js_access) {
      return nullptr;
    }
    // For scriptable background pages, if one already exists, close it (even
    // if it was specified in the manifest).
    service->DeleteBackgroundContents(existing);
  }

  // Passed all the checks, so this should be created as a BackgroundContents.
  if (allow_js_access) {
    return service->CreateBackgroundContents(
        source_site_instance, opener, is_new_browsing_instance, frame_name,
        extension->id(), partition_config, session_storage_namespace);
  }

  // If script access is not allowed, create the the background contents in a
  // new SiteInstance, so that a separate process is used. We must not use any
  // of the passed-in routing IDs, as they are objects in the opener's
  // process.
  BackgroundContents* contents = service->CreateBackgroundContents(
      content::SiteInstance::Create(source_site_instance->GetBrowserContext()),
      nullptr, is_new_browsing_instance, frame_name, extension->id(),
      partition_config, session_storage_namespace);

  // When a separate process is used, the original renderer cannot access the
  // new window later, thus we need to navigate the window now.
  content::NavigationController::LoadURLParams params(target_url);
  params.is_renderer_initiated = true;
  if (opener) {
    params.initiator_origin = opener->GetLastCommittedOrigin();
    params.initiator_process_id = opener->GetProcess()->GetID();
  } else {
    params.initiator_origin = url::Origin::Create(opener_url);
  }
  params.source_site_instance = source_site_instance;
  contents->web_contents()->GetController().LoadURLWithParams(params);

  return contents;
}

std::unique_ptr<ChromePopupNavigationDelegate> MaybeBlockPopupOrGetDelegate(
    BrowserWindowInterface* browser,
    content::WebContents* source,
    const content::OpenURLParams& params) {
  NavigateParams nav_params(browser, params.url, params.transition);
  nav_params.FillNavigateParamsFromOpenURLParams(params);
  nav_params.source_contents = source;
  nav_params.tabstrip_add_types = AddTabTypes::ADD_NONE;
  if (params.user_gesture) {
    nav_params.window_action = NavigateParams::WindowAction::kShowWindow;
  }
  if (nav_params.disposition ==
          ui::mojom::WindowOpenDisposition::kNewSplitView &&
      !params.user_gesture) {
    nav_params.disposition =
        ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  auto popup_delegate =
      std::make_unique<ChromePopupNavigationDelegate>(std::move(nav_params));

  if (source && blocked_content::ConsiderForPopupBlocking(
                    popup_delegate->nav_params()->disposition)) {
    popup_delegate.reset(static_cast<ChromePopupNavigationDelegate*>(
        blocked_content::MaybeBlockPopup(
            source, nullptr, std::move(popup_delegate), &params,
            blink::mojom::WindowFeatures(),
            HostContentSettingsMapFactory::GetForProfile(
                source->GetBrowserContext()))
            .release()));
  }

  return popup_delegate;
}

}  // namespace

BrowserWebContentsDelegate::BrowserWebContentsDelegate(
    BrowserWindowInterface* browser,
    ExclusiveAccessManager& exclusive_access_manager,
    chrome::BrowserCommandController& command_controller,
    UnloadController& unload_controller,
    web_app::AppBrowserController* app_browser_controller,
    BrowserWindow& window,
    DesktopBrowserWindowCapabilities& capabilities,
    BrowserUiController& browser_ui_controller)
    : exclusive_access_manager_(exclusive_access_manager),
      command_controller_(command_controller),
      unload_controller_(unload_controller),
      app_browser_controller_(app_browser_controller),
      window_(window),
      capabilities_(capabilities),
      browser_ui_controller_(browser_ui_controller),
      browser_(*browser),
      scoped_data_holder_(browser->GetUnownedUserDataHost(), *this) {}

BrowserWebContentsDelegate* BrowserWebContentsDelegate::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

const BrowserWebContentsDelegate* BrowserWebContentsDelegate::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

BrowserWebContentsDelegate::~BrowserWebContentsDelegate() = default;

content::PictureInPictureResult
BrowserWebContentsDelegate::EnterPictureInPicture(
    content::WebContents* web_contents) {
  return PictureInPictureWindowManager::GetInstance()
      ->EnterVideoPictureInPicture(web_contents);
}

void BrowserWebContentsDelegate::ExitPictureInPicture() {
  PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
}

content::KeyboardEventProcessingResult
BrowserWebContentsDelegate::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  // Forward keyboard events to the manager for fullscreen / mouse lock. This
  // may consume the event (e.g., Esc exits fullscreen mode).
  // TODO(koz): Write a test for this http://crbug.com/40647724.
  if (exclusive_access_manager_->HandleUserKeyEvent(event)) {
    return content::KeyboardEventProcessingResult::HANDLED;
  }

  return window_->PreHandleKeyboardEvent(event);
}

bool BrowserWebContentsDelegate::PreHandleMouseEvent(
    content::WebContents* source,
    const blink::WebMouseEvent& event) {
#if BUILDFLAG(IS_CHROMEOS)
  // Consume back/forward `kMouseDown` and `kMouseUp` before renderer dispatch
  // while locked so `kMouseDown` does not trigger `BackNavigationLikely()` and
  // `kMouseUp` cannot reach `WebContentsImpl::HandleMouseEvent()`. Track
  // suppressed `kMouseDown` presses so a `kMouseUp` after exiting locked
  // fullscreen is also consumed instead of navigating; entering locked
  // fullscreen mid-press consumes `kMouseUp` and drops the release from the
  // renderer.
  bool* suppressed_down = nullptr;
  if (event.button == blink::WebPointerProperties::Button::kBack) {
    suppressed_down = &suppressed_back_mouse_down_;
  } else if (event.button == blink::WebPointerProperties::Button::kForward) {
    suppressed_down = &suppressed_forward_mouse_down_;
  } else {
    return false;
  }

  const bool blocked = IsBrowserNavigationBlockedByLockedState(&*browser_);
  if (event.GetType() == blink::WebInputEvent::Type::kMouseDown) {
    *suppressed_down = blocked;
    return blocked;
  }
  if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
    const bool suppress = blocked || *suppressed_down;
    *suppressed_down = false;
    return suppress;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return false;
}

bool BrowserWebContentsDelegate::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  DevToolsWindow* devtools_window =
      DevToolsWindow::GetInstanceForInspectedWebContents(source);
  return (devtools_window && devtools_window->ForwardKeyboardEvent(event)) ||
         window_->HandleKeyboardEvent(event);
}

void BrowserWebContentsDelegate::RequestPointerLock(
    content::WebContents* web_contents,
    bool user_gesture,
    bool last_unlocked_by_target) {
  exclusive_access_manager_->pointer_lock_controller()->RequestToLockPointer(
      web_contents, user_gesture, last_unlocked_by_target);
}

void BrowserWebContentsDelegate::LostPointerLock() {
  exclusive_access_manager_->pointer_lock_controller()
      ->ExitExclusiveAccessToPreviousState();
}

bool BrowserWebContentsDelegate::AllowKeyboardLockForInnerContents(
    content::WebContents* web_contents) {
  return capabilities_->AllowKeyboardLockForInnerContents(web_contents);
}

void BrowserWebContentsDelegate::RequestKeyboardLock(
    content::WebContents* web_contents,
    bool esc_key_locked) {
  exclusive_access_manager_->keyboard_lock_controller()->RequestKeyboardLock(
      web_contents, esc_key_locked);
}

void BrowserWebContentsDelegate::CancelKeyboardLockRequest(
    content::WebContents* web_contents) {
  exclusive_access_manager_->keyboard_lock_controller()
      ->CancelKeyboardLockRequest(web_contents);
}

void BrowserWebContentsDelegate::SetTopControlsShownRatio(
    content::WebContents* web_contents,
    float ratio) {
  window_->SetTopControlsShownRatio(web_contents, ratio);
}

int BrowserWebContentsDelegate::GetTopControlsHeight() {
  return window_->GetTopControlsHeight();
}

bool BrowserWebContentsDelegate::DoBrowserControlsShrinkRendererSize(
    content::WebContents* contents) {
  return window_->DoBrowserControlsShrinkRendererSize(contents);
}

int BrowserWebContentsDelegate::GetVirtualKeyboardHeight(
    content::WebContents* contents) {
  // This API is currently only used by View Transitions when the virtual
  // keyboard resizes content.  On desktop platforms, the virtual keyboard can
  // only inset the visual viewport so it shouldn't ever be called.
  NOTIMPLEMENTED();
  return 0;
}

void BrowserWebContentsDelegate::SetTopControlsGestureScrollInProgress(
    bool in_progress) {
  window_->SetTopControlsGestureScrollInProgress(in_progress);
}

bool BrowserWebContentsDelegate::CanOverscrollContent() {
#if defined(USE_AURA)
  return OverscrollPrefManager::From(&browser_.get())->CanOverscrollContent();
#else
  return false;
#endif
}

bool BrowserWebContentsDelegate::ShouldPreserveAbortedURLs(
    content::WebContents* source) {
  // Allow failed URLs to stick around in the omnibox on the NTP, but not when
  // other pages have committed.
  Profile* profile = Profile::FromBrowserContext(source->GetBrowserContext());
  if (!profile || !source->GetController().GetLastCommittedEntry()) {
    return false;
  }
  GURL committed_url(source->GetController().GetLastCommittedEntry()->GetURL());
  return search::IsNTPOrRelatedURL(committed_url, profile);
}

void BrowserWebContentsDelegate::SetFocusToLocationBar() {
  // Two differences between this and FocusLocationBar():
  // (1) This doesn't get recorded in user metrics, since it's called
  //     internally.
  // (2) This is called with |is_user_initiated| == false, because this is a
  //     renderer initiated focus (this method is a WebContentsDelegate
  //     override).
  window_->SetFocusToLocationBar(false);
}

void BrowserWebContentsDelegate::PreHandleDragUpdate(
    const content::DropData& drop_data,
    const gfx::PointF& client_pt) {
  window_->PreHandleDragUpdate(drop_data, client_pt);
}

void BrowserWebContentsDelegate::PreHandleDragExit() {
  window_->PreHandleDragExit();
}

void BrowserWebContentsDelegate::HandleDragEnded() {
  window_->HandleDragEnded();
}

bool BrowserWebContentsDelegate::CanDragEnter(
    content::WebContents* source,
    const content::DropData& data,
    blink::DragOperationsMask operations_allowed) {
#if BUILDFLAG(IS_CHROMEOS)
  // Disallow drag-and-drop navigation for Settings windows which do not support
  // external navigation.
  if ((operations_allowed & blink::kDragOperationLink) &&
      chrome::SettingsWindowManager::GetInstance()->IsSettingsBrowser(
          &browser_.get())) {
    return false;
  }
#endif
  return true;
}

void BrowserWebContentsDelegate::CreateSmsPrompt(
    content::RenderFrameHost*,
    const std::vector<url::Origin>&,
    const std::string& one_time_code,
    base::OnceClosure on_confirm,
    base::OnceClosure on_cancel) {
  // TODO(crbug.com/40103792): implementation left pending deliberately.
  std::move(on_confirm).Run();
}

bool BrowserWebContentsDelegate::ShouldAllowRunningInsecureContent(
    content::WebContents* web_contents,
    bool allowed_per_prefs,
    const url::Origin& origin,
    const GURL& resource_url) {
  // Note: this implementation is a mirror of
  // ContentSettingsObserver::allowRunningInsecureContent.
  if (allowed_per_prefs) {
    return true;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile);
  return content_settings->GetContentSetting(
             web_contents->GetLastCommittedURL(), GURL(),
             ContentSettingsType::MIXEDSCRIPT) == CONTENT_SETTING_ALLOW;
}

void BrowserWebContentsDelegate::OnDidBlockNavigation(
    content::WebContents* web_contents,
    const GURL& blocked_url,
    const GURL& initiator_url,
    const url::Origin& initiator_origin,
    scoped_refptr<content::InitiatorNavigationState> initiator_navigation_state,
    blink::mojom::NavigationBlockedReason reason) {
  if (reason ==
      blink::mojom::NavigationBlockedReason::kRedirectWithNoUserGesture) {
    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents);
    if (auto* framebust_helper =
            tab ? FramebustBlockTabHelper::From(tab) : nullptr) {
      framebust_helper->AddBlockedUrl(blocked_url, initiator_origin,
                                      initiator_navigation_state,
                                      base::NullCallback());
    }
  }
}

bool BrowserWebContentsDelegate::IsBackForwardCacheSupported(
    content::WebContents& web_contents) {
  return true;
}

content::PreloadingEligibility
BrowserWebContentsDelegate::IsPrerender2Supported(
    content::WebContents& web_contents,
    content::PreloadingTriggerType trigger_type) {
  // Privileged content never prerenders, including in a tab. See
  // PrivilegedWebContents::IsPrerender2Supported().
  if (web_contents.IsPrivileged()) {
    return content::PreloadingEligibility::kPreloadingUnsupportedByWebContents;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents.GetBrowserContext());
  return prefetch::IsSomePreloadingEnabled(*profile->GetPrefs());
}

bool BrowserWebContentsDelegate::ShouldShowStaleContentOnEviction(
    content::WebContents* source) {
#if BUILDFLAG(IS_CHROMEOS)
  return source == browser_->GetTabStripModel()->GetActiveWebContents();
#else
  return false;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

content::WebContents* BrowserWebContentsDelegate::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  TRACE_EVENT1("navigation", "BrowserWebContentsDelegate::OpenURLFromTab",
               "source", source);
#if DCHECK_IS_ON()
  CHECK(params.Valid(), base::NotFatalUntil::M162);
#endif

  if ((browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS)) {
    DevToolsWindow* window = DevToolsWindow::AsDevToolsWindow(source);
    CHECK(window, base::NotFatalUntil::M162);
    return window->OpenURLFromTab(source, params,
                                  std::move(navigation_handle_callback));
  }

  const actor::ActorNewWebContentsAction actor_action =
      actor::GetActorOpenURLAction(source, params);
  if (actor_action == actor::ActorNewWebContentsAction::kSuppress) {
    return nullptr;
  }

  tabs::TabInterface* const source_tab =
      source ? tabs::TabInterface::MaybeGetFromContents(source) : nullptr;
  const bool is_already_split =
      params.disposition == ui::mojom::WindowOpenDisposition::kNewSplitView &&
      source_tab && source_tab->IsSplit();

  auto popup_delegate =
      MaybeBlockPopupOrGetDelegate(&browser_.get(), source, params);
  if (!popup_delegate) {
    return nullptr;
  }

  if (actor_action == actor::ActorNewWebContentsAction::kForceCurrentTab) {
    // If an ExecutionEngine is acting on the source tab and disallows opening
    // new WebContents (for example a renderer-initiated modifier click without
    // `RequiresOpeningWebContents()`), redirect the navigation into the same
    // tab (matching `CreateCustomWebContents()`). Clear `frame_tree_node_id`
    // so a subframe navigation redirects the main tab, and clear
    // `should_replace_current_entry` so it pushes a new history entry.
    NavigateParams* nav_params = popup_delegate->nav_params();
    nav_params->disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
    nav_params->frame_tree_node_id = content::FrameTreeNodeId();
    nav_params->should_replace_current_entry = false;
  }

  const bool is_popup =
      source && blocked_content::ConsiderForPopupBlocking(
                    popup_delegate->nav_params()->disposition);
  // Navigate() may synchronously destroy `source`, e.g. by exiting auto-PiP.
  base::WeakPtr<content::WebContents> weak_source =
      source ? source->GetWeakPtr() : nullptr;

  chrome::ConfigureTabGroupForNavigation(popup_delegate->nav_params());

  base::WeakPtr<content::NavigationHandle> navigation_handle =
      Navigate(popup_delegate->nav_params());

  if (navigation_handle_callback && navigation_handle) {
    std::move(navigation_handle_callback).Run(*navigation_handle);
  }

  content::WebContents* navigated_or_inserted_contents =
      popup_delegate->nav_params()->navigated_or_inserted_contents;

  TRACE_EVENT_INSTANT(
      "navigation", "BrowserWebContentsDelegate::OpenURLFromTab_Result",
      "navigated_or_inserted_contents", navigated_or_inserted_contents);

  if (is_already_split && popup_delegate->nav_params()->disposition ==
                              ui::mojom::WindowOpenDisposition::kNewSplitView) {
    // If the source was already split and the disposition was not normalized,
    // the partner pane was navigated instead of creating a new tab. Return
    // |source| so that WebContentsImpl::OpenURL() sees new_contents == this and
    // skips the DidOpenRequestedURL notification, which is only meant for newly
    // created WebContents.
    return weak_source.get();
  }

  if (is_popup && weak_source && navigated_or_inserted_contents) {
    auto* tracker = blocked_content::PopupTracker::CreateForWebContents(
        navigated_or_inserted_contents, weak_source.get(),
        popup_delegate->nav_params()->disposition);
    tracker->set_is_trusted(
        params.triggering_event_info !=
        blink::mojom::TriggeringEventInfo::kFromUntrustedEvent);
  }

  return navigated_or_inserted_contents;
}

void BrowserWebContentsDelegate::NavigationStateChanged(
    content::WebContents* source,
    content::InvalidateTypes changed_flags) {
  // If we're shutting down we should refuse to process this message.
  // See crbug.com/40827720; it's possible that a WebContents sends navigation
  // state messages while destructing during browser tear-down. Ironically we
  // can't use IsShuttingDown() because by this point the browser is entirely
  // removed from the browser list.
  if (browser_->IsDeleteScheduled()) {
    return;
  }

  // Only update the UI when something visible has changed.
  if (changed_flags) {
    browser_ui_controller_->ScheduleUIUpdate(source, changed_flags);
  }

  // We can synchronously update commands since they will only change once per
  // navigation, so we don't have to worry about flickering. We do, however,
  // need to update the command state early on load to always present usable
  // actions in the face of slow-to-commit pages.
  if (changed_flags &
      (content::INVALIDATE_TYPE_URL | content::INVALIDATE_TYPE_LOAD |
       content::INVALIDATE_TYPE_TAB)) {
    command_controller_->TabStateChanged();
  }

  if (app_browser_controller_) {
    app_browser_controller_->UpdateCustomTabBarVisibility(true);
  }
}

void BrowserWebContentsDelegate::VisibleSecurityStateChanged(
    content::WebContents* source) {
  // When the current tab's security state changes, we need to update the URL
  // bar to reflect the new state.
  CHECK(source, base::NotFatalUntil::M162);
  if (browser_->GetTabStripModel()->GetActiveWebContents() == source) {
    window_->UpdateToolbarSecurityState();

    if (app_browser_controller_) {
      app_browser_controller_->UpdateCustomTabBarVisibility(true);
    }
  }
}

content::WebContents* BrowserWebContentsDelegate::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // Handle a window.open() split tab request. The renderer chooses a tab or
  // popup disposition as the fallback, and the browser decides whether to
  // create the split. The renderer doesn't send the request if the user's
  // click modifiers chose the disposition (e.g. ctrl-click for a background
  // tab), so those are handled as usual.
  if (window_features.is_split) {
    // Only the renderer sets `is_split`, and content rejects it as a bad
    // message if the feature is disabled. Other callers either forward the
    // features of such a request (e.g. DevTools or guest views), or pass
    // default features.
    CHECK(base::FeatureList::IsEnabled(blink::features::kWindowOpenSplitTab));
    if (CanOpenWindowOpenSplitTab(*browser_, source, disposition)) {
      disposition = ui::mojom::WindowOpenDisposition::kNewSplitView;
    }
  }

  FullscreenController* fullscreen_controller =
      exclusive_access_manager_->fullscreen_controller();
#if BUILDFLAG(IS_MAC)
  // On the Mac, the convention is to turn popups into new tabs when in browser
  // fullscreen mode. Only worry about user-initiated fullscreen as showing a
  // popup in HTML5 fullscreen would have kicked the page out of fullscreen.
  // However if this Browser is for an app or the popup is being requested on a
  // different display, we don't want to turn popups into new tabs. Popups
  // should open as new windows instead.
  display::Screen* screen = display::Screen::Get();
  bool targeting_different_display =
      screen && source && source->GetContentNativeView() &&
      screen->GetDisplayNearestView(source->GetContentNativeView()) !=
          screen->GetDisplayMatching(window_features.bounds);
  if (!app_browser_controller_ &&
      disposition == ui::mojom::WindowOpenDisposition::kNewPopup &&
      fullscreen_controller->IsFullscreenForBrowser() &&
      !targeting_different_display) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }
#endif

  if (disposition == ui::mojom::WindowOpenDisposition::kNewSplitView &&
      !user_gesture) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  // Measure split tab requests that fall back to a new tab or popup. The
  // renderer measures requests that it drops due to the user's click modifiers.
  if (window_features.is_split && source &&
      disposition != ui::mojom::WindowOpenDisposition::kNewSplitView) {
    page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
        source->GetPrimaryMainFrame(),
        blink::mojom::WebFeature::kSplitTabRequestNotGranted);
  }

  // At this point the |new_contents| is beyond the popup blocker, but we use
  // the same logic for determining if the popup tracker needs to be attached.
  if (source && blocked_content::ConsiderForPopupBlocking(disposition)) {
    blocked_content::PopupTracker::CreateForWebContents(new_contents.get(),
                                                        source, disposition);
  }

  // Postpone activating popups opened by content-fullscreen tabs. This permits
  // popups on other screens and retains fullscreen focus for exit accelerators.
  // Popups are activated when the opener exits fullscreen, which happens
  // immediately if the popup would overlap the fullscreen window.
  // Allow fullscreen-within-tab openers to open popups normally.
  NavigateParams::WindowAction window_action =
      NavigateParams::WindowAction::kShowWindow;
  if (disposition == ui::mojom::WindowOpenDisposition::kNewPopup &&
      fullscreen_controller->GetFullscreenState(source).target_mode ==
          content::FullscreenMode::kContent) {
    window_action = NavigateParams::WindowAction::kShowWindowInactive;
    fullscreen_controller->FullscreenTabOpeningPopup(source,
                                                     new_contents.get());
    // Defer popup creation if the opener has a fullscreen transition in
    // progress. This works around a defect on Mac where separate displays
    // cannot switch their independent spaces simultaneously
    // (crbug.com/40221919)
    auto web_contents_creation_callback = base::BindOnce(
        &chrome::AddWebContents, &*browser_, source, std::move(new_contents),
        target_url, disposition, window_features, window_action, user_gesture);
    fullscreen_controller->RunOrDeferUntilTransitionIsComplete(base::BindOnce(
        base::IgnoreResult(std::move(web_contents_creation_callback))));
    return nullptr;
  }

  // If a backgrounded actor task triggered a new tab/popup, don't interrupt the
  // user.
  if (source && actor::IsRunningBackgroundActorTask(*source)) {
    if (disposition == ui::mojom::WindowOpenDisposition::kNewPopup) {
      window_action = NavigateParams::WindowAction::kShowWindowInactive;
    } else if (disposition ==
               ui::mojom::WindowOpenDisposition::kNewForegroundTab) {
      disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    }
  }

  return chrome::AddWebContents(&*browser_, source, std::move(new_contents),
                                target_url, disposition, window_features,
                                window_action, user_gesture);
}

void BrowserWebContentsDelegate::ActivateContents(
    content::WebContents* contents) {
  // A WebContents can ask to activate after it's been removed from the
  // TabStripModel. See https://crbug.com/40679349
  int index = browser_->GetTabStripModel()->GetIndexOfWebContents(contents);
  if (index == TabStripModel::kNoTab) {
    return;
  }
  browser_->GetTabStripModel()->ActivateTabAt(index);
  window_->Activate();
}

bool BrowserWebContentsDelegate::IsContentsActive(
    content::WebContents* contents) {
  return browser_->GetTabStripModel()->GetActiveWebContents() == contents;
}

void BrowserWebContentsDelegate::LoadingStateChanged(
    content::WebContents* source,
    bool should_show_loading_ui) {
  browser_ui_controller_->ScheduleUIUpdate(source,
                                           content::INVALIDATE_TYPE_LOAD);
  browser_ui_controller_->UpdateWindowForLoadingStateChanged(
      source, should_show_loading_ui);
}

void BrowserWebContentsDelegate::CloseContents(content::WebContents* source) {
  unload_controller_->CloseContents(source);
}

void BrowserWebContentsDelegate::SetContentsBounds(content::WebContents* source,
                                                   const gfx::Rect& bounds) {
  if ((browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL)) {
    return;
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (platform_util::IsBrowserLockedFullscreen(&*browser_)) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::vector<blink::mojom::WebFeature> features = {
      blink::mojom::WebFeature::kMovedOrResizedPopup};
  if (creation_timer_.Elapsed() > base::Seconds(2)) {
    // Additionally measure whether a popup was moved after creation, to
    // distinguish between popups that reposition themselves after load and
    // those which move popups continuously.
    features.push_back(
        blink::mojom::WebFeature::kMovedOrResizedPopup2sAfterCreation);
  }

  page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
      source->GetPrimaryMainFrame(), std::move(features));
  window_->SetBounds(bounds);
}

void BrowserWebContentsDelegate::UpdateTargetURL(content::WebContents* source,
                                                 const GURL& url) {
  std::vector<StatusBubble*> status_bubbles =
      browser_ui_controller_->GetStatusBubbles();
  for (StatusBubble* status_bubble : status_bubbles) {
    StatusBubbleViews* status_bubble_views =
        static_cast<StatusBubbleViews*>(status_bubble);
    ContentsWebView* anchor =
        static_cast<ContentsWebView*>(status_bubble_views->base_view());
    if (source == anchor->GetWebContents()) {
      status_bubble->SetURL(url);
      break;
    }
  }
}

void BrowserWebContentsDelegate::ContentsMouseEvent(
    content::WebContents* source,
    const ui::Event& event) {
  const ui::EventType type = event.type();
  const bool exited = type == ui::EventType::kMouseExited;
  // Disregard synthesized events, and mouse enter and exit, which may occur
  // without explicit user input events during window state changes.
  if (type != ui::EventType::kMouseEntered && !exited &&
      !event.IsSynthesized()) {
    exclusive_access_manager_->OnUserInput();
  }

  // Mouse motion events update the status bubble, if it exists.
  std::vector<StatusBubble*> status_bubbles =
      browser_ui_controller_->GetStatusBubbles();
  for (StatusBubble* status_bubble : status_bubbles) {
    StatusBubbleViews* status_bubble_views =
        static_cast<StatusBubbleViews*>(status_bubble);
    ContentsWebView* anchor =
        static_cast<ContentsWebView*>(status_bubble_views->base_view());
    if (source == anchor->GetWebContents() &&
        (type == ui::EventType::kMouseMoved || exited)) {
      status_bubble->MouseMoved(exited);
      if (exited) {
        status_bubble->SetURL(GURL());
      }
      break;
    }
  }
}

void BrowserWebContentsDelegate::ContentsZoomChange(bool zoom_in) {
  chrome::ExecuteCommand(&*browser_, zoom_in ? IDC_ZOOM_PLUS : IDC_ZOOM_MINUS);
}

bool BrowserWebContentsDelegate::TakeFocus(content::WebContents* source,
                                           bool reverse) {
  return false;
}

bool BrowserWebContentsDelegate::DidAddMessageToConsole(
    content::WebContents* source,
    blink::mojom::ConsoleMessageLevel log_level,
    const std::u16string& message,
    int32_t line_no,
    const std::u16string& source_id) {
  static bool is_headless_mode = headless::IsHeadlessMode();
  if (is_headless_mode) {
    const bool is_builtin_component = !!source->GetWebUI();
    headless::LogConsoleMessage(log_level, message, line_no,
                                is_builtin_component, source_id);
    return true;
  }
  return false;
}

void BrowserWebContentsDelegate::BeforeUnloadFired(
    content::WebContents* web_contents,
    bool proceed,
    bool* proceed_to_fire_unload) {
  unload_controller_->BeforeUnloadFired(web_contents, proceed,
                                        proceed_to_fire_unload);
}

bool BrowserWebContentsDelegate::ShouldFocusLocationBarByDefault(
    content::WebContents* source) {
  // Navigations in background tabs shouldn't change the focus state of the
  // omnibox, since it's associated with the foreground tab.
  if (source != browser_->GetTabStripModel()->GetActiveWebContents()) {
    return false;
  }

  // This should be based on the pending entry if there is one, so that
  // back/forward navigations to the NTP are handled.  The visible entry can't
  // be used here, since back/forward navigations are not treated as visible
  // entries to avoid URL spoofs.
  content::NavigationEntry* entry =
      source->GetController().GetPendingEntry()
          ? source->GetController().GetPendingEntry()
          : source->GetController().GetLastCommittedEntry();
  if (entry) {
    const GURL& url = entry->GetURL();
    const GURL& virtual_url = entry->GetVirtualURL();

    if (virtual_url.SchemeIs(content::kViewSourceScheme)) {
      return false;
    }

    if (search::IsNewTabOrigin(url) || search::IsNewTabOrigin(virtual_url)) {
      return true;
    }

    if (search::IsSplitViewNewTabPage(url)) {
      return true;
    }
  }

  return search::NavEntryIsInstantNTP(source, entry);
}

bool BrowserWebContentsDelegate::ShouldFocusPageAfterCrash(
    content::WebContents* source) {
  // Focus only the active page when reloading after a crash, otherwise
  // return false. This is to ensure background reloads via hovercard
  // don't end up causing a focus loss which results in its dismissal.
  return source == browser_->GetTabStripModel()->GetActiveWebContents();
}

bool BrowserWebContentsDelegate::ShowRepostFormWarningDialog(
    content::WebContents* source) {
  TabModalConfirmDialog::Create(
      std::make_unique<RepostFormWarningController>(source), source);
  return true;
}

std::unique_ptr<content::EyeDropper> BrowserWebContentsDelegate::OpenEyeDropper(
    content::RenderFrameHost* frame,
    content::EyeDropperListener* listener) {
  return window_->OpenEyeDropper(frame, listener);
}

bool BrowserWebContentsDelegate::ShouldUseInstancedSystemMediaControls() const {
  return (browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP) ||
         (browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP);
}

void BrowserWebContentsDelegate::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    content::WebContents* contents) {
  if (app_browser_controller_) {
    app_browser_controller_->DraggableRegionsChanged(regions, contents);
  }
}

std::vector<blink::mojom::RelatedApplicationPtr>
BrowserWebContentsDelegate::GetSavedRelatedApplications(
    content::WebContents* web_contents) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  CHECK(profile);
  if (!web_app::AreWebAppsEnabled(profile)) {
    return {};
  }
  const webapps::AppId* app_id =
      web_app::WebAppTabHelper::GetAppId(web_contents);
  if (!app_id || app_id->empty()) {
    return {};
  }
  web_app::WebAppProvider* provider =
      web_app::WebAppProvider::GetForWebApps(profile);
  CHECK(provider);
  std::vector<blink::Manifest::RelatedApplication> saved_related_apps =
      provider->registrar_unsafe().GetRelatedApplications(*app_id);
  std::vector<blink::mojom::RelatedApplicationPtr> related_apps_ptr;
  for (const auto& app : saved_related_apps) {
    auto related_app = blink::mojom::RelatedApplication::New();
    related_app->platform =
        base::UTF16ToUTF8(app.platform.value_or(std::u16string()));
    related_app->id = base::UTF16ToUTF8(app.id.value_or(std::u16string()));
    if (!app.url.is_empty()) {
      related_app->url = app.url.spec();
    }
    related_apps_ptr.push_back(std::move(related_app));
  }
  return related_apps_ptr;
}

content::WebContents* BrowserWebContentsDelegate::GetResponsibleWebContents(
    content::WebContents* web_contents) {
  // Tabs are the proper choice for modal scope.
  return web_contents;
}

std::optional<gfx::Rect> BrowserWebContentsDelegate::GetWindowBoundsInScreen() {
  // Note that `GetBounds` here returns the screen coordinate bounds
  // from the browser widget. This is not to be confused with
  // `views::View::bounds()` which returns parent-relative bounds.
  return window_->GetBounds();
}

bool BrowserWebContentsDelegate::IsWebContentsCreationOverridden(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    content::mojom::WindowContainerType window_container_type,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url) {
  if (actor::ShouldForceSameTabForActor(opener)) {
    // If an ExecutionEngine is acting on the opener, prevent it from creating a
    // new WebContents. We'll instead force the navigation to happen in the same
    // tab (or suppress unsupported dispositions in CreateCustomWebContents).
    // Note, we do this even if the task isn't active (e.g. paused) so that a
    // user action on behalf of the actor has the same behavior since the
    // resumed task will still be fixed to the tab.
    return true;
  }

  return (window_container_type ==
              content::mojom::WindowContainerType::BACKGROUND &&
          ShouldCreateBackgroundContents(browser_->GetProfile(),
                                         source_site_instance, opener_url,
                                         frame_name));
}

content::WebContents* BrowserWebContentsDelegate::CreateCustomWebContents(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    bool is_new_browsing_instance,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    const content::StoragePartitionConfig& partition_config,
    content::SessionStorageNamespaceHandle* session_storage_namespace) {
  const actor::ActorNewWebContentsAction actor_action =
      actor::GetActorNewWebContentsAction(opener, disposition);
  if (actor_action == actor::ActorNewWebContentsAction::kSuppress) {
    return nullptr;
  }
  if (actor_action == actor::ActorNewWebContentsAction::kForceCurrentTab) {
    auto* opener_contents = content::WebContents::FromRenderFrameHost(opener);
    // If an ExecutionEngine is acting on the opener, we force the navigation
    // to happen in the same tab.
    content::NavigationController::LoadURLParams params(target_url);
    params.initiator_frame_token = opener->GetFrameToken();
    params.initiator_process_id = opener->GetProcess()->GetID();
    params.initiator_origin = opener->GetLastCommittedOrigin();
    params.source_site_instance = source_site_instance;
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    params.is_renderer_initiated = true;
    opener_contents->GetController().LoadURLWithParams(params);
    VLOG(1) << "Actor treated window open as same tab navigation. "
            << target_url;
    return nullptr;
  }

  BackgroundContents* background_contents = CreateBackgroundContents(
      browser_->GetProfile(), source_site_instance, opener, opener_url,
      is_new_browsing_instance, frame_name, target_url, partition_config,
      session_storage_namespace);
  if (background_contents) {
    return background_contents->web_contents();
  }
  return nullptr;
}

void BrowserWebContentsDelegate::WebContentsCreated(
    content::WebContents* source_contents,
    const content::GlobalRenderFrameHostId& opener_id,
    const std::string& frame_name,
    const GURL& target_url,
    content::WebContents* new_contents) {
  // Note: Consult owners before adding new code here.
  // This method is called from WebContentsImpl::CreateNewWindow() for a created
  // `new_contents`. This occurs before ownership of `new_contents` is
  // transferred to Browser and `new_contents` is added to a TabModel. Tab
  // specific initialization should be performed by TabModel and not added here.

  // SafeBrowsingNavigationObserver relies on recording a precise sequence of
  // navigation events, with tabs tracked via their SessionID, managed by
  // SessionTabHelper. The current safe browsing implementation requires
  // tracking new contents from the moment of creation, at which point TabModel
  // and tab helpers have not yet been initialized for `new_contents`.
  // Explicitly instantiate the SessionTabHelper here to ensure SessionIDs are
  // available when needed.
  // TODO(crbug.com/362038317): Once SafeBrowsingNavigationObserver is updated
  // to track `new_contents` after it is added to its TabModel this override can
  // be removed.
  CreateSessionServiceTabHelper(new_contents);
}

void BrowserWebContentsDelegate::RendererUnresponsive(
    content::WebContents* source,
    content::RenderWidgetHost* render_widget_host,
    base::RepeatingClosure hang_monitor_restarter) {
  // Don't show the page hung dialog when a HTML popup hangs because
  // the dialog will take the focus and immediately close the popup.
  content::RenderWidgetHostView* view = render_widget_host->GetView();
  if (view && !render_widget_host->GetView()->IsHTMLFormPopup()) {
    TabDialogs::FromWebContents(source)->ShowHungRendererDialog(
        render_widget_host, std::move(hang_monitor_restarter));
  }
}

void BrowserWebContentsDelegate::RendererResponsive(
    content::WebContents* source,
    content::RenderWidgetHost* render_widget_host) {
  content::RenderWidgetHostView* view = render_widget_host->GetView();
  if (view && !render_widget_host->GetView()->IsHTMLFormPopup()) {
    TabDialogs::FromWebContents(source)->HideHungRendererDialog(
        render_widget_host);
  }
}

content::JavaScriptDialogManager*
BrowserWebContentsDelegate::GetJavaScriptDialogManager(
    content::WebContents* source) {
  if (content::JavaScriptDialogManager* interceptor =
          actor::JavaScriptDialogInterceptor::MaybeGetForWebContents(source)) {
    return interceptor;
  }
  return javascript_dialogs::TabModalDialogManager::FromWebContents(source);
}

void BrowserWebContentsDelegate::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   params);
}

void BrowserWebContentsDelegate::EnumerateDirectory(
    content::WebContents* web_contents,
    scoped_refptr<content::FileSelectListener> listener,
    const base::FilePath& path) {
  FileSelectHelper::EnumerateDirectory(web_contents, std::move(listener), path);
}

bool BrowserWebContentsDelegate::GetCanResize() {
  return window_->GetCanResize();
}

bool BrowserWebContentsDelegate::GetIsAlwaysOnTopPopup() {
  return browser_->GetType() == BrowserWindowInterface::Type::TYPE_FLOATING &&
         !DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
             &*browser_);
}

bool BrowserWebContentsDelegate::CanUseWindowingControls(
    content::RenderFrameHost* requesting_frame) {
  if (!app_browser_controller_) {
    requesting_frame->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "API called from something else than a web_app.");
    return false;
  }
  auto* fullscreen_controller =
      BrowserWindowFullscreenController::From(&*browser_);
  bool is_locked_or_forced_fullscreen =
      fullscreen_controller && fullscreen_controller->IsForceFullscreen();
#if BUILDFLAG(IS_CHROMEOS)
  is_locked_or_forced_fullscreen =
      is_locked_or_forced_fullscreen ||
      platform_util::IsBrowserLockedFullscreen(&*browser_);
#endif  // BUILDFLAG(IS_CHROMEOS)
  if (is_locked_or_forced_fullscreen) {
    requesting_frame->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "API is unavailable while the window is in locked or forced "
        "fullscreen.");
    return false;
  }
  return true;
}

void BrowserWebContentsDelegate::MinimizeFromWebAPI() {
  window_->Minimize();
}

void BrowserWebContentsDelegate::MaximizeFromWebAPI() {
  window_->Maximize();
}

void BrowserWebContentsDelegate::RestoreFromWebAPI() {
  window_->Restore();
}

void BrowserWebContentsDelegate::SetResizableFromWebAPI(bool resizable) {
  // TODO(crbug.com/355026937): Eliminate this BrowserView reference.
  if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(&*browser_)) {
    browser_view->SetResizableFromWebApi(resizable);
  }
}

ui::mojom::WindowShowState BrowserWebContentsDelegate::GetWindowShowState()
    const {
  return window_->GetWindowShowState();
}

bool BrowserWebContentsDelegate::CanEnterFullscreenModeForTab(
    content::RenderFrameHost* requesting_frame) {
  // If the tab strip isn't editable then a drag session is in progress, and it
  // is not safe to enter fullscreen. https://crbug.com/40059349
  if (!browser_->GetTabStripModel()->delegate()->IsTabStripEditable()) {
    return false;
  }

  return exclusive_access_manager_->fullscreen_controller()
      ->CanEnterFullscreenModeForTab(requesting_frame);
}

void BrowserWebContentsDelegate::EnterFullscreenModeForTab(
    content::RenderFrameHost* requesting_frame,
    const blink::mojom::FullscreenOptions& options) {
  exclusive_access_manager_->fullscreen_controller()->EnterFullscreenModeForTab(
      requesting_frame, FullscreenTabParams{options.display_id});
}

void BrowserWebContentsDelegate::ExitFullscreenModeForTab(
    content::WebContents* web_contents) {
  exclusive_access_manager_->fullscreen_controller()->ExitFullscreenModeForTab(
      web_contents);
}

bool BrowserWebContentsDelegate::IsFullscreenForTabOrPending(
    const content::WebContents* web_contents) {
  const content::FullscreenState state = GetFullscreenState(web_contents);
  return state.target_mode == content::FullscreenMode::kContent ||
         state.target_mode == content::FullscreenMode::kPseudoContent;
}

content::FullscreenState BrowserWebContentsDelegate::GetFullscreenState(
    const content::WebContents* web_contents) const {
  return exclusive_access_manager_->fullscreen_controller()->GetFullscreenState(
      web_contents);
}

blink::mojom::DisplayMode BrowserWebContentsDelegate::GetDisplayMode(
    const content::WebContents* web_contents) {
  if (window_->IsFullscreen()) {
    return blink::mojom::DisplayMode::kFullscreen;
  }

  const BrowserWindowInterface::Type type = browser_->GetType();
  if ((type == BrowserWindowInterface::Type::TYPE_FLOATING)) {
    return blink::mojom::DisplayMode::kPictureInPicture;
  }

  if ((type == BrowserWindowInterface::Type::TYPE_APP) ||
      (type == BrowserWindowInterface::Type::TYPE_DEVTOOLS) ||
      (type == BrowserWindowInterface::Type::TYPE_APP_POPUP)) {
    if (app_browser_controller_ &&
        app_browser_controller_->HasMinimalUiButtons()) {
      return blink::mojom::DisplayMode::kMinimalUi;
    }

    if (app_browser_controller_ &&
        app_browser_controller_->AppUsesWindowControlsOverlay() &&
        !web_contents->GetWindowsControlsOverlayRect().IsEmpty()) {
      return blink::mojom::DisplayMode::kWindowControlsOverlay;
    }

    if (app_browser_controller_ && app_browser_controller_->AppUsesTabbed()) {
      return blink::mojom::DisplayMode::kTabbed;
    }

    if (app_browser_controller_ &&
        app_browser_controller_->AppUsesUnframedMode() &&
        window_->IsUnframedModeEnabled()) {
      return blink::mojom::DisplayMode::kUnframed;
    }

    return blink::mojom::DisplayMode::kStandalone;
  }

  return blink::mojom::DisplayMode::kBrowser;
}

blink::mojom::ApplicationContext
BrowserWebContentsDelegate::GetApplicationContext(
    const content::WebContents* /*web_contents*/) {
  // An application context is a top-level browsing context to which a web app
  // manifest has been applied, i.e. a web-app window. Unlike the applied
  // display mode, this signal is independent of presentation state such as
  // fullscreen or picture-in-picture.
  return app_browser_controller_
             ? blink::mojom::ApplicationContext::kApplication
             : blink::mojom::ApplicationContext::kNone;
}

namespace {

// Returns the extension that owns `requesting_frame` when the frame is hosted
// in a privileged extension process, or null otherwise.
const extensions::Extension* GetExtensionForProtocolHandler(
    content::RenderFrameHost* requesting_frame) {
  content::BrowserContext* context = requesting_frame->GetBrowserContext();
  extensions::ProcessMap* process_map = extensions::ProcessMap::Get(context);
  const extensions::Extension* owner_extension =
      extensions::ProcessManager::Get(context)->GetExtensionForRenderFrameHost(
          requesting_frame);
  if (owner_extension &&
      process_map->IsPrivilegedExtensionProcess(
          *owner_extension, requesting_frame->GetProcess()->GetID())) {
    return owner_extension;
  }
  return nullptr;
}

// Creates a ProtocolHandler for a navigator.registerProtocolHandler request.
// Handlers registered from a privileged extension page are tagged with the
// owning extension's id so that they are removed when the extension is
// disabled or uninstalled.
custom_handlers::ProtocolHandler CreateProtocolHandlerForFrame(
    content::RenderFrameHost* requesting_frame,
    const std::string& protocol,
    const GURL& url) {
  if (const extensions::Extension* extension =
          GetExtensionForProtocolHandler(requesting_frame)) {
    custom_handlers::ProtocolHandler handler =
        custom_handlers::ProtocolHandler::CreateExtensionProtocolHandler(
            protocol, url, extension->id());
    // Handlers registered via the JS API go through the permission prompt and
    // so are confirmed at registration time, unlike manifest handlers.
    handler.Confirm();
    return handler;
  }
  return custom_handlers::ProtocolHandler::CreateProtocolHandler(
      protocol, url, blink::ProtocolHandlerSecurityLevel::kStrict);
}

}  // namespace

blink::ProtocolHandlerSecurityLevel
BrowserWebContentsDelegate::GetProtocolHandlerSecurityLevel(
    content::RenderFrameHost* requesting_frame) {
  return GetExtensionForProtocolHandler(requesting_frame)
             ? blink::ProtocolHandlerSecurityLevel::kExtensionFeatures
             : blink::ProtocolHandlerSecurityLevel::kStrict;
}

void BrowserWebContentsDelegate::RegisterProtocolHandler(
    content::RenderFrameHost* requesting_frame,
    const std::string& protocol,
    const GURL& url,
    bool user_gesture) {
  content::BrowserContext* context = requesting_frame->GetBrowserContext();
  if (context->IsOffTheRecord()) {
    return;
  }

  auto* web_contents =
      content::WebContents::FromRenderFrameHost(requesting_frame);

  custom_handlers::ProtocolHandler handler =
      CreateProtocolHandlerForFrame(requesting_frame, protocol, url);

  // The parameters's normalization process defined in the spec has been already
  // applied in the WebContentImpl class, so at this point it shouldn't be
  // possible to create an invalid handler.
  // https://html.spec.whatwg.org/multipage/system-state.html#normalize-protocol-handler-parameters
  CHECK(handler.IsValid(), base::NotFatalUntil::M162);

  custom_handlers::ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(context);
  if (registry->IsNoOpRegisterHandlerRequest(handler)) {
    return;
  }

  const bool auto_accept = registry->registration_mode() ==
                           custom_handlers::RphRegistrationMode::kAutoAccept;
  // A request without a user gesture must not change the registry, unless
  // automation accepts it for the user.
  const bool handler_replaced =
      (user_gesture || auto_accept) && registry->AttemptReplace(handler);

  // Automation in auto-accept mode decides for the user without any UI, so the
  // gesture doesn't matter there.
  if (auto_accept) {
    if (!handler_replaced) {
      registry->OnAcceptRegisterProtocolHandler(handler);
    }
    return;
  }

  // TODO(carlscab): This should probably be FromFrame() once it becomes
  // PageSpecificContentSettingsDelegate
  auto* page_content_settings_delegate =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);
  if (!user_gesture) {
    // A request without a user gesture must not change the registry, not even
    // to replace a handler of the same origin: the user decides in the bubble.
    page_content_settings_delegate->set_pending_protocol_handler(handler);
    page_content_settings_delegate->set_previous_protocol_handler(
        registry->GetHandlerFor(handler.protocol()));
    window_->GetLocationBar()->UpdateContentSettingsIcons();
    return;
  }

  // Make sure content-setting icon is turned off in case the page does
  // ungestured and gestured RPH calls.
  page_content_settings_delegate->ClearPendingProtocolHandler();
  window_->GetLocationBar()->UpdateContentSettingsIcons();

  if (handler_replaced) {
    return;
  }

  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  if (permission_request_manager) {
    // ForSecurityDropFullscreen() can exit fullscreen across related
    // WebContents, which can execute observers or spin a nested event pump that
    // synchronously destroys the requesting frame (e.g. if an iframe is
    // detached). Track the frame weakly and ensure it is still alive and active
    // before adding the request.
    content::WeakDocumentPtr weak_document =
        requesting_frame->GetWeakDocumentPtr();
    auto blocker = web_contents->ForSecurityDropFullscreen(
        /*display_id=*/display::kInvalidDisplayId);
    content::RenderFrameHost* rfh = weak_document.AsRenderFrameHostIfValid();
    if (!blocker || !rfh || !rfh->IsActive()) {
      return;
    }

    // The permission prompt must attribute the request to the initiator frame
    // that called navigator.registerProtocolHandler, rather than the target
    // handler URL. For web pages these are always same-origin, but extensions
    // can register cross-origin HTTPS endpoints; attributing the prompt to the
    // target URL would allow an extension to spoof the prompt as coming from
    // the target origin.
    permission_request_manager->AddRequest(
        rfh, std::make_unique<
                 custom_handlers::RegisterProtocolHandlerPermissionRequest>(
                 registry, handler, rfh->GetLastCommittedOrigin(),
                 std::move(*blocker)));
  }
}

void BrowserWebContentsDelegate::UnregisterProtocolHandler(
    content::RenderFrameHost* requesting_frame,
    const std::string& protocol,
    const GURL& url,
    bool user_gesture) {
  // user_gesture will be used in case we decide to have confirmation bubble
  // for user while un-registering the handler.
  content::BrowserContext* context = requesting_frame->GetBrowserContext();
  if (context->IsOffTheRecord()) {
    return;
  }

  custom_handlers::ProtocolHandler handler =
      CreateProtocolHandlerForFrame(requesting_frame, protocol, url);

  custom_handlers::ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(context);
  registry->HandleUnregisterHandlerRequest(handler);
}

void BrowserWebContentsDelegate::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Privileged content can't capture media by default, including in a tab. See
  // PrivilegedWebContents::RequestMediaAccessPermission().
  if (web_contents->IsPrivileged()) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED, /*ui=*/nullptr);
    return;
  }
  const extensions::Extension* extension =
      GetExtensionForOrigin(browser_->GetProfile(), request.security_origin);
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), extension);
}

void BrowserWebContentsDelegate::ProcessSelectAudioOutput(
    const content::SelectAudioOutputRequest& request,
    content::SelectAudioOutputCallback callback) {
#if defined(TOOLKIT_VIEWS)
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessSelectAudioOutputRequest(
      &*browser_, request, std::move(callback));
#else
  std::move(callback).Run(
      base::unexpected(content::SelectAudioOutputError::kUnknown));
#endif
}

bool BrowserWebContentsDelegate::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host->GetBrowserContext());
  const extensions::Extension* extension =
      GetExtensionForOrigin(profile, security_origin.GetURL());
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type,
                                   extension);
}

std::string BrowserWebContentsDelegate::GetTitleForMediaControls(
    content::WebContents* web_contents) {
  return app_browser_controller_
             ? app_browser_controller_->GetTitleForMediaControls()
             : std::string();
}

void BrowserWebContentsDelegate::PrintCrossProcessSubframe(
    content::WebContents* web_contents,
    const gfx::Rect& rect,
    int document_cookie,
    content::RenderFrameHost* subframe_host) const {
  auto* client = printing::PrintCompositeClient::FromWebContents(web_contents);
  if (client) {
    client->PrintCrossProcessSubframe(rect, document_cookie, subframe_host);
  }
}

void BrowserWebContentsDelegate::CapturePaintPreviewOfSubframe(
    content::WebContents* web_contents,
    const gfx::Rect& rect,
    const base::UnguessableToken& guid,
    content::RenderFrameHost* render_frame_host) {
  auto* client =
      paint_preview::PaintPreviewClient::FromWebContents(web_contents);
  if (client) {
    client->CaptureSubframePaintPreview(guid, rect, render_frame_host);
  }
}
