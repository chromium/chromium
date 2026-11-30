// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"

#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_scrim_view.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/features.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/zoom/page_zoom.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_zoom.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

constexpr SkColor kDarkModeBackgroundColor = SkColorSetRGB(34, 36, 43);

void UpdateToolbarStateForUrl(const GURL& url,
                              ContextualTasksUiService* ui_service,
                              ContextualTasksUIBase* toolbar_ui) {
  const bool is_ai_url = ui_service && ui_service->IsAiUrl(url);
  toolbar_ui->SetIsAiPage(is_ai_url);
  toolbar_ui->UpdateProfileIndicator(url);

  std::string query_value;
  if (is_ai_url && net::GetValueForKeyInQuery(url, "q", &query_value) &&
      !query_value.empty()) {
    toolbar_ui->SetThreadTitle(query_value);
  } else {
    toolbar_ui->SetThreadTitle(std::nullopt);
  }
}

// Returns the zoom change that the browser's accelerator table binds to
// `event`, or std::nullopt if `event` is not a zoom accelerator.
std::optional<content::PageZoom> GetPageZoomForKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  if (event.GetType() != blink::WebInputEvent::Type::kRawKeyDown) {
    return std::nullopt;
  }
  const ui::Accelerator accelerator =
      ui::GetAcceleratorFromNativeWebKeyboardEvent(event);
  for (const AcceleratorMapping& mapping : GetAcceleratorList()) {
    if (mapping.keycode != accelerator.key_code() ||
        mapping.modifiers != accelerator.modifiers()) {
      continue;
    }
    switch (mapping.command_id) {
      case IDC_ZOOM_PLUS:
        return content::PAGE_ZOOM_IN;
      case IDC_ZOOM_MINUS:
        return content::PAGE_ZOOM_OUT;
      case IDC_ZOOM_NORMAL:
        return content::PAGE_ZOOM_RESET;
      default:
        return std::nullopt;
    }
  }
  return std::nullopt;
}

}  // namespace

// static
void ContextualTasksWebView::ConfigureWebContentsBackground(
    content::WebContents* wc,
    Profile* profile) {
  if (!wc || !profile) {
    return;
  }
  // Use a transparent base background on the WebContents so that
  // ContextualTasksWebView's solid background color (rgb(34, 36, 43) in dark
  // mode, white in light mode) shows through before the page's styles finish
  // loading. Passing an opaque base background color in dark mode causes
  // Blink's StyleEngine::UpdateColorSchemeBackground to substitute the default
  // dark color-adjust canvas (#121212) via
  // LocalFrameView::ShouldUseColorAdjustBackground().
  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      wc, SK_ColorTRANSPARENT);
  wc->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  const bool is_dark_mode =
      contextual_tasks::ShouldUseDarkModeForProfile(profile);
  blink::web_pref::WebPreferences prefs = wc->GetOrCreateWebPreferences();
  prefs.preferred_color_scheme =
      is_dark_mode ? blink::mojom::PreferredColorScheme::kDark
                   : blink::mojom::PreferredColorScheme::kLight;
  wc->SetWebPreferences(prefs);
}

ContextualTasksWebView::ContextualTasksWebView(
    BrowserWindowInterface* browser_window,
    content::WebContents* toolbar_web_contents,
    content::WebContents* scrim_web_contents)
    : browser_window_(browser_window),
      owns_toolbar_web_contents_(toolbar_web_contents == nullptr),
      owns_scrim_web_contents_(scrim_web_contents == nullptr) {
  SetProperty(views::kElementIdentifierKey,
              kContextualTasksSidePanelWebViewElementId);

  SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);

  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    const bool is_dark_mode = contextual_tasks::ShouldUseDarkModeForProfile(
        browser_window->GetProfile());
    const SkColor background_color =
        is_dark_mode ? kDarkModeBackgroundColor : SK_ColorWHITE;
    SetBackground(views::CreateSolidBackground(background_color));

    views::BoxLayout* layout =
        SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kVertical));

    toolbar_web_view_ = AddChildView(
        std::make_unique<views::WebView>(browser_window->GetProfile()));
    if (toolbar_web_contents) {
      ConfigureWebContentsBackground(toolbar_web_contents,
                                     browser_window->GetProfile());
      toolbar_web_view_->SetWebContents(toolbar_web_contents);
    } else {
      ConfigureWebContentsBackground(toolbar_web_view_->GetWebContents(),
                                     browser_window->GetProfile());
    }

    toolbar_web_view_->SetPreferredSize(gfx::Size(0, 46));
    webui::SetBrowserWindowInterface(toolbar_web_view_->GetWebContents(),
                                     browser_window);
    if (owns_toolbar_web_contents_) {
      toolbar_web_view_->LoadInitialURL(
          GURL(chrome::kChromeUIContextualTasksToolbarURL));
    }

    infobar_container_ =
        AddChildView(std::make_unique<InfoBarContainerView>(this));

    auto content_container = std::make_unique<views::View>();
    content_container->SetLayoutManager(std::make_unique<views::FillLayout>());
    content_container->SetBackground(
        views::CreateSolidBackground(background_color));

    content_web_view_ = content_container->AddChildView(
        std::make_unique<views::WebView>(browser_window->GetProfile()));

    scrim_view_ = content_container->AddChildView(
        std::make_unique<ContextualTasksScrimView>(
            browser_window->GetProfile()));
    if (scrim_web_contents) {
      ConfigureWebContentsBackground(scrim_web_contents,
                                     browser_window->GetProfile());
      scrim_view_->SetWebContents(scrim_web_contents);
    } else {
      scrim_view_->LoadInitialURL(
          GURL(chrome::kChromeUIContextualTasksGhostLoaderURL));
      ConfigureWebContentsBackground(scrim_view_->GetWebContents(),
                                     browser_window->GetProfile());
    }
    is_error_page_visible_ = scrim_view_->is_showing_error_page();
    UpdateScrimVisibility();
    webui::SetBrowserWindowInterface(scrim_view_->GetWebContents(),
                                     browser_window);

    content_container_ = AddChildView(std::move(content_container));
    layout->SetFlexForView(content_container_, 1);
  } else {
    SetLayoutManager(std::make_unique<views::FillLayout>());
    content_web_view_ = AddChildView(
        std::make_unique<views::WebView>(browser_window->GetProfile()));
  }
}

ContextualTasksWebView::~ContextualTasksWebView() {
  Observe(nullptr);
  if (toolbar_web_view_ && toolbar_web_view_->web_contents()) {
    if (owns_toolbar_web_contents_) {
      webui::SetBrowserWindowInterface(toolbar_web_view_->GetWebContents(),
                                       nullptr);
    } else {
      toolbar_web_view_->SetWebContents(nullptr);
    }
  }
  if (scrim_view_ && scrim_view_->web_contents()) {
    if (owns_scrim_web_contents_) {
      webui::SetBrowserWindowInterface(scrim_view_->GetWebContents(), nullptr);
    } else {
      scrim_view_->SetWebContents(nullptr);
    }
  }
  if (infobar_container_) {
    infobar_container_->ChangeInfoBarManager(nullptr);
  }
  SetWebContents(nullptr);
}

base::WeakPtr<ContextualTasksWebView> ContextualTasksWebView::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void ContextualTasksWebView::SetWebContents(content::WebContents* wc) {
  if (content_web_view_->web_contents() == wc) {
    return;
  }

  if (content_web_view_->web_contents()) {
    if (!content_web_view_->web_contents()->IsBeingDestroyed()) {
      content_web_view_->web_contents()->WasHidden();
    }
    content_web_view_->web_contents()->SetDelegate(nullptr);
  }
  DetachWebContentsModalDialogManager(content_web_view_->web_contents());

  AttachWebContentsModalDialogManager(wc);
  if (IsContextualTasksSidePanelRearchitectureEnabled() && wc &&
      browser_window_ && browser_window_->GetProfile()) {
    ConfigureWebContentsBackground(wc, browser_window_->GetProfile());
  }
  content_web_view_->SetWebContents(wc);

  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (wc) {
      infobars::ContentInfoBarManager::CreateForWebContents(wc);
      // `WebContents` created for the side panel never go through
      // `TabHelpers::AttachTabHelpers()`, so attach the `ZoomController` that
      // `HandleKeyboardEvent()` and `ContentsZoomChange()` zoom through.
      zoom::ZoomController::CreateForWebContents(wc);
    }
    if (infobar_container_) {
      infobar_container_->ChangeInfoBarManager(
          wc ? infobars::ContentInfoBarManager::FromWebContents(wc) : nullptr);
    }
    ignore_next_stop_loading_for_about_blank_ = false;
    Observe(wc);
    UpdateToolbarStateFromWebContents(wc);
    if (wc) {
      bool should_show_ghost_loader = false;
      if (browser_window_ && browser_window_->GetProfile()) {
        auto* ui_service =
            ContextualTasksUiServiceFactory::GetForBrowserContext(
                browser_window_->GetProfile());
        if (ui_service) {
          bool is_waiting = IsTaskWaitingForUrl();
          bool is_loading = wc->IsLoading();
          const GURL& url = wc->GetVisibleURL();
          bool is_ai = ui_service->IsAiUrl(url);
          if (is_waiting) {
            should_show_ghost_loader = true;
          } else if (is_loading) {
            if (!url.is_empty() && !url.IsAboutBlank() && !is_ai) {
              should_show_ghost_loader = true;
            }
          }
        }
      }
      SetGhostLoaderVisible(should_show_ghost_loader);
    } else {
      SetGhostLoaderVisible(false);
    }
  }

  if (wc) {
    if (GetWidget()) {
      wc->WasShown();
    }
    wc->SetDelegate(this);
    extensions::SetViewType(wc, extensions::mojom::ViewType::kComponent);
  }
}

content::WebContents* ContextualTasksWebView::web_contents() const {
  return content_web_view_ ? content_web_view_->web_contents() : nullptr;
}

void ContextualTasksWebView::RequestContentViewFocus() {
  content_web_view_->RequestFocus();
}

void ContextualTasksWebView::SetGhostLoaderVisible(bool visible) {
  if (!scrim_view_) {
    return;
  }
  if (visible && !GetIsGhostLoaderEnabled()) {
    return;
  }
  is_ghost_loader_visible_ = visible;
  UpdateScrimVisibility();
}

bool ContextualTasksWebView::IsGhostLoaderVisible() const {
  return scrim_view_ && scrim_view_->GetVisible() &&
         !scrim_view_->is_showing_error_page();
}

void ContextualTasksWebView::SetErrorPageVisible(bool visible) {
  if (!scrim_view_) {
    return;
  }
  if (visible && !GetIsProtectedPageErrorEnabled()) {
    return;
  }
  is_error_page_visible_ = visible;
  UpdateScrimVisibility();
}

bool ContextualTasksWebView::IsErrorPageVisible() const {
  return scrim_view_ && scrim_view_->GetVisible() &&
         scrim_view_->is_showing_error_page();
}

void ContextualTasksWebView::AnnounceAlert(const std::u16string& text) {
  if (!toolbar_web_view_ || text.empty()) {
    return;
  }
  if (toolbar_web_view_->GetWidget()) {
    pending_alert_.reset();
    toolbar_web_view_->GetViewAccessibility().AnnounceAlert(text);
    return;
  }
  if (!has_attached_to_widget_) {
    pending_alert_ = text;
  }
}

void ContextualTasksWebView::AddedToWidget() {
  has_attached_to_widget_ = true;
  if (content_web_view_ && content_web_view_->web_contents()) {
    content_web_view_->web_contents()->WasShown();
  }
  if (pending_alert_.has_value() && toolbar_web_view_ &&
      toolbar_web_view_->GetWidget()) {
    std::u16string alert = *std::exchange(pending_alert_, std::nullopt);
    toolbar_web_view_->GetViewAccessibility().AnnounceAlert(alert);
  }
}

void ContextualTasksWebView::OnThemeChanged() {
  views::View::OnThemeChanged();
  if (!IsContextualTasksSidePanelRearchitectureEnabled() || !browser_window_ ||
      !browser_window_->GetProfile()) {
    return;
  }

  Profile* profile = browser_window_->GetProfile();
  const SkColor background_color =
      contextual_tasks::ShouldUseDarkModeForProfile(profile)
          ? kDarkModeBackgroundColor
          : SK_ColorWHITE;
  SetBackground(views::CreateSolidBackground(background_color));
  if (content_container_) {
    content_container_->SetBackground(
        views::CreateSolidBackground(background_color));
  }

  if (toolbar_web_view_) {
    ConfigureWebContentsBackground(toolbar_web_view_->web_contents(), profile);
  }
  if (scrim_view_) {
    ConfigureWebContentsBackground(scrim_view_->web_contents(), profile);
  }
  if (web_contents()) {
    ConfigureWebContentsBackground(web_contents(), profile);
  }
}

void ContextualTasksWebView::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    ignore_next_stop_loading_for_about_blank_ = true;
    return;
  }
  ignore_next_stop_loading_for_about_blank_ = false;

  bool is_ai_url = false;
  if (browser_window_ && browser_window_->GetProfile()) {
    auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
        browser_window_->GetProfile());
    if (ui_service && ui_service->IsAiUrl(url)) {
      is_ai_url = true;
    }
  }

  if (is_ai_url) {
    SetGhostLoaderVisible(false);
  } else {
    SetGhostLoaderVisible(true);
    if (auto* toolbar_ui = GetToolbarUI()) {
      toolbar_ui->SetIsAiPage(false);
    }
  }
}

void ContextualTasksWebView::DidRedirectNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    return;
  }

  bool is_ai_url = false;
  if (browser_window_ && browser_window_->GetProfile()) {
    auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
        browser_window_->GetProfile());
    if (ui_service && ui_service->IsAiUrl(url)) {
      is_ai_url = true;
    }
  }

  if (is_ai_url) {
    SetGhostLoaderVisible(false);
  } else {
    SetGhostLoaderVisible(true);
    if (auto* toolbar_ui = GetToolbarUI()) {
      toolbar_ui->SetIsAiPage(false);
    }
  }
}

void ContextualTasksWebView::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  if (!navigation_handle->IsSameDocument()) {
    const GURL& url = navigation_handle->GetURL();
    if (url.is_empty() || url.IsAboutBlank()) {
      ignore_next_stop_loading_for_about_blank_ = true;
      return;
    }
  }

  if (!navigation_handle->HasCommitted()) {
    if (!navigation_handle->IsSameDocument()) {
      UpdateToolbarStateFromWebContents(web_contents(),
                                        /*use_last_committed_url=*/true);
      if (IsTaskWaitingForUrl()) {
        return;
      }
      SetGhostLoaderVisible(false);
    }
    return;
  }

  if (navigation_handle->IsErrorPage()) {
    if (auto* toolbar_ui = GetToolbarUI()) {
      toolbar_ui->SetIsAiPage(false);
      toolbar_ui->SetThreadTitle(std::nullopt);
      toolbar_ui->UpdateProfileIndicator(GURL());
    }
    if (IsTaskWaitingForUrl()) {
      return;
    }
    SetGhostLoaderVisible(false);
    return;
  }

  auto* toolbar_ui = GetToolbarUI();
  if (!toolbar_ui) {
    return;
  }

  ContextualTasksUiService* ui_service = nullptr;
  if (browser_window_ && browser_window_->GetProfile()) {
    ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
        browser_window_->GetProfile());
  }

  UpdateToolbarStateForUrl(navigation_handle->GetURL(), ui_service, toolbar_ui);
  toolbar_ui->MaybeTriggerPinningPromo();

  if (ui_service) {
    const GURL& previous_url =
        navigation_handle->GetPreviousPrimaryMainFrameURL();
    const bool was_on_srp = ui_service->IsSearchResultsUrl(previous_url) &&
                            !ui_service->IsAiUrl(previous_url);
    if (was_on_srp && ui_service->IsAiUrl(navigation_handle->GetURL())) {
      if (auto* tab = browser_window_->GetActiveTabInterface()) {
        if (auto* controller = LensSearchController::From(tab)) {
          controller->CloseLensAsync(lens::LensOverlayDismissalSource::
                                         kContextualTasksSrpToAimTransition);
        }
      }
    }
  }
}

void ContextualTasksWebView::DidFirstVisuallyNonEmptyPaint() {
  if (web_contents()) {
    const GURL& visible_url = web_contents()->GetVisibleURL();
    const GURL& committed_url = web_contents()->GetLastCommittedURL();
    if (visible_url.is_empty() || visible_url.IsAboutBlank() ||
        committed_url.IsAboutBlank()) {
      return;
    }
  }
  SetGhostLoaderVisible(false);
}

void ContextualTasksWebView::DidStopLoading() {
  if (ignore_next_stop_loading_for_about_blank_) {
    ignore_next_stop_loading_for_about_blank_ = false;
    return;
  }
  if (IsTaskWaitingForUrl()) {
    return;
  }
  if (web_contents() &&
      (web_contents()->IsLoading() ||
       web_contents()->GetLastCommittedURL().IsAboutBlank())) {
    return;
  }
  SetGhostLoaderVisible(false);
}

bool ContextualTasksWebView::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  // The browser's zoom commands always act on the active tab, so zoom the side
  // panel contents here, before the accelerator reaches the browser, when they
  // are what the user is interacting with.
  // TODO(b/547282732): Support macOS, where accelerators that use a modifier
  // key are dispatched to the main menu before reaching the `WebContents`.
  if (IsContextualTasksSidePanelRearchitectureEnabled() &&
      source == web_contents()) {
    if (const std::optional<content::PageZoom> zoom =
            GetPageZoomForKeyboardEvent(event)) {
      zoom::PageZoom::Zoom(source, *zoom);
      return true;
    }
  }
  return views::WebContentsDelegateViews<
      ContextualTasksWebView>::HandleKeyboardEvent(source, event);
}

void ContextualTasksWebView::ContentsZoomChange(bool zoom_in) {
  if (!IsContextualTasksSidePanelRearchitectureEnabled() || !web_contents()) {
    return;
  }
  zoom::PageZoom::Zoom(
      web_contents(), zoom_in ? content::PAGE_ZOOM_IN : content::PAGE_ZOOM_OUT);
}

void ContextualTasksWebView::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Handle the media access requests for voice search by routing them through
  // `MediaCaptureDevicesDispatcher`.
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), /*extension=*/nullptr);
}

content::WebContents* ContextualTasksWebView::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (!source || source != web_contents()) {
    return nullptr;
  }

  // Allow the side panel's own WebUI (`chrome://contextual-tasks`) to reload or
  // navigate itself in-place without forwarding to the active browser tab.
  if (params.disposition == ui::mojom::WindowOpenDisposition::kCurrentTab &&
      ContextualTasksUiService::IsContextualTasksUrl(params.url)) {
    content::NavigationController::LoadURLParams load_url_params(params);
    base::WeakPtr<content::NavigationHandle> navigation_handle =
        source->GetController().LoadURLWithParams(load_url_params);
    if (navigation_handle_callback && navigation_handle) {
      std::move(navigation_handle_callback).Run(*navigation_handle);
    }
    return source;
  }

  if (!browser_window_) {
    VLOG(1) << "Cannot find browser to open URL from tab.";
    return nullptr;
  }

  tabs::TabInterface* active_tab = browser_window_->GetActiveTabInterface();
  if (!active_tab) {
    return nullptr;
  }

  // Resolve the frame that requested this navigation.
  content::RenderFrameHost* source_rfh = nullptr;
  if (params.initiator_frame_token.has_value()) {
    source_rfh = content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            params.initiator_process_id, params.initiator_frame_token.value()));
  } else {
    source_rfh = content::RenderFrameHost::FromID(
        params.source_render_process_id, params.source_render_frame_id);
  }
  // Only an initiator that actually lives in this side panel (including an
  // embedded <webview> guest) may be trusted; treat anything else as an unknown
  // initiator so that its state (notably user activation) is not attributed to
  // this side panel.
  if (source_rfh && content::WebContents::FromRenderFrameHost(source_rfh)
                            ->GetOutermostWebContents() != web_contents()) {
    source_rfh = nullptr;
  }

  // Restrict forwarded navigations to valid HTTP/HTTPS URLs.
  if (!params.url.is_valid() || !params.url.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }

  content::OpenURLParams modified_params = params;

  // Sanitize `user_gesture` and `disposition` unless the request was created by
  // the browser for a context menu command. Note that IPCs sent from the legacy
  // `chrome://contextual-tasks` WebUI frame have `is_renderer_initiated`
  // cleared by `Navigator::RequestOpenURL()`, so checking
  // `!params.started_from_context_menu` ensures those IPCs are still validated.
  if (params.is_renderer_initiated || !params.started_from_context_menu) {
    if (modified_params.user_gesture && !ConsumeUserActivation(source_rfh)) {
      modified_params.user_gesture = false;
    }

    switch (modified_params.disposition) {
      case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      case ui::mojom::WindowOpenDisposition::kNewPopup:
      case ui::mojom::WindowOpenDisposition::kNewWindow:
        break;
      default:
        modified_params.disposition =
            ui::mojom::WindowOpenDisposition::kNewForegroundTab;
        break;
    }
  }

  // Reset frame_tree_node_id to prevent mismatched frame tree lookups in the
  // target navigation controller.
  modified_params.frame_tree_node_id = content::FrameTreeNodeId();

  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      source->GetBrowserContext());
  auto* controller = ContextualTasksPanelController::From(browser_window_);
  std::optional<ContextualTask> current_task =
      controller ? controller->GetCurrentTask() : std::nullopt;

  // For verified user-activated navigations in the rearchitected side panel
  // (such as links clicked in subframes or `window.open()` with `noopener`),
  // route through `ContextualTasksUiService::HandleNavigation` so that side
  // panel parameter injection, citation handling, active-tab clobbering, and
  // task association apply consistently. Unactivated requests must continue to
  // fall through to the active tab's delegate so `PopupBlockerTabHelper` can
  // block them.
  if (modified_params.user_gesture && !params.started_from_context_menu &&
      IsContextualTasksSidePanelRearchitectureEnabled() && ui_service &&
      ui_service->HandleNavigation(
          modified_params, source, /*is_from_embedded_page=*/false,
          /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
          /*is_mobile_ua=*/false, modified_params.initiator_origin,
          source_rfh ? std::make_optional(source_rfh->GetGlobalFrameToken())
                     : std::nullopt,
          blink::mojom::WindowFeatures())) {
    return nullptr;
  }

  // Pass the active tab's WebContents as the source so the navigation pipeline
  // has the correct context to evaluate disposition and popup blocking rules.
  content::WebContents* tab_contents = active_tab->GetContents();
  if (tab_contents && tab_contents->GetDelegate()) {
    content::WebContents* new_contents =
        tab_contents->GetDelegate()->OpenURLFromTab(
            tab_contents, modified_params,
            std::move(navigation_handle_callback));
    if (new_contents && new_contents != tab_contents &&
        new_contents->GetBrowserContext() == source->GetBrowserContext()) {
      if (ui_service && current_task) {
        ui_service->AssociateWebContentsToTask(new_contents,
                                               current_task->GetTaskId());
      }
      TabListInterface* tab_list = TabListInterface::From(browser_window_);
      tabs::TabInterface* new_tab =
          tabs::TabInterface::MaybeGetFromContents(new_contents);
      if (tab_list && new_tab && new_tab != active_tab &&
          tab_list->GetIndexOfTab(new_tab->GetHandle()) !=
              ::tab_list::kNoTabIndex) {
        tab_list->SetOpenerForTab(new_tab->GetHandle(),
                                  active_tab->GetHandle());
      }
    }
    return new_contents;
  }
  return nullptr;
}

void ContextualTasksWebView::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  // Show the native file picker for `<input type="file">` in the hosted page.
  // The default `WebContentsDelegate` implementation cancels the request.
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   params);
}

std::optional<gfx::Rect> ContextualTasksWebView::GetWindowBoundsInScreen() {
  if (browser_window_ && browser_window_->GetWindow()) {
    return browser_window_->GetWindow()->GetBounds();
  }
  return std::nullopt;
}

web_modal::WebContentsModalDialogHost*
ContextualTasksWebView::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser) {
    return nullptr;
  }
  return browser->GetWebContentsModalDialogHostForWindow();
}

void ContextualTasksWebView::InfoBarContainerStateChanged(bool is_animating) {
  if (infobar_container_) {
    infobar_container_->SetVisible(!infobar_container_->IsEmpty());
  }
  InvalidateLayout();
}

void ContextualTasksWebView::AttachWebContentsModalDialogManager(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  web_modal::WebContentsModalDialogManager::CreateForWebContents(web_contents);
  web_modal::WebContentsModalDialogManager::FromWebContents(web_contents)
      ->SetDelegate(this);
}

void ContextualTasksWebView::DetachWebContentsModalDialogManager(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  auto* dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  if (dialog_manager) {
    dialog_manager->SetDelegate(nullptr);
  }
}

bool ContextualTasksWebView::IsTaskWaitingForUrl() const {
  if (!browser_window_ || !browser_window_->GetProfile() || !web_contents()) {
    return false;
  }
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window_->GetProfile());
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents());
  return ui_service && helper && helper->task_id().has_value() &&
         ui_service->IsTaskWaitingForUrl(helper->task_id().value());
}

ContextualTasksUIBase* ContextualTasksWebView::GetToolbarUI() const {
  if (!toolbar_web_view_) {
    return nullptr;
  }
  return ContextualTasksUIBase::FromWebContents(
      toolbar_web_view_->web_contents());
}

void ContextualTasksWebView::UpdateToolbarStateFromWebContents(
    content::WebContents* wc,
    bool use_last_committed_url) {
  auto* toolbar_ui = GetToolbarUI();
  if (!toolbar_ui) {
    return;
  }

  if (!wc || !browser_window_ || !browser_window_->GetProfile()) {
    toolbar_ui->SetIsAiPage(false);
    toolbar_ui->SetThreadTitle(std::nullopt);
    toolbar_ui->UpdateProfileIndicator(GURL());
    return;
  }

  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window_->GetProfile());
  const GURL& url =
      use_last_committed_url ? wc->GetLastCommittedURL() : wc->GetVisibleURL();
  UpdateToolbarStateForUrl(url, ui_service, toolbar_ui);
}

void ContextualTasksWebView::UpdateScrimVisibility() {
  if (!scrim_view_) {
    return;
  }
  if (is_error_page_visible_) {
    scrim_view_->SetShowErrorPage(true);
    scrim_view_->SetVisible(true);
    return;
  }
  scrim_view_->SetShowErrorPage(false);
  scrim_view_->SetVisible(is_ghost_loader_visible_);
}

bool ContextualTasksWebView::ConsumeUserActivation(
    content::RenderFrameHost* source_rfh) {
  if (!source_rfh) {
    return false;
  }
  if (source_rfh->ConsumeTransientUserActivation()) {
    return true;
  }
  content::WebContents* source_wc =
      content::WebContents::FromRenderFrameHost(source_rfh);
  if (!source_wc || !source_wc->HasRecentInteraction()) {
    return false;
  }
  const base::TimeTicks interaction_time =
      source_wc->GetLastInteractionTimeTicks();
  if (interaction_time <= last_consumed_interaction_time_) {
    return false;
  }
  last_consumed_interaction_time_ = interaction_time;
  return true;
}

BEGIN_METADATA(ContextualTasksWebView)
END_METADATA

}  // namespace contextual_tasks
