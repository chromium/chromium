// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/state_transitions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "base/trace_event/named_trigger.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_dispatcher.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/tabs/split_tab_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/glic/glic_actor_task_icon.h"
#include "chrome/browser/ui/views/glic/glic_button.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button.h"
#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_constants.h"
#include "chrome/browser/ui/views/toolbar/webui_home_control.h"
#include "chrome/browser/ui/views/toolbar/webui_overflow_button.h"
#include "chrome/browser/ui/views/toolbar/webui_performance_intervention_control.h"
#include "chrome/browser/ui/views/toolbar/webui_split_tabs_control.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_extensions_container_wrapper.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/browser_controls_adapter_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_drag_state.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_drop_navigator.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/ukm/content/source_url_recorder.h"
#include "components/user_education/common/user_education_class_properties.h"
#include "components/viz/common/features.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/result_codes.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "net/base/filename_util.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/display/screen.h"
#include "ui/gfx/draggable_region.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/accessible_pane_view.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_manager_base.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_util_mac.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "ui/views/widget/widget_delegate.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

using Code = mojo_base::mojom::Code;
using Error = mojo_base::mojom::Error;

constexpr char kHistogramToolbarRenderProcessGone[] =
    "InitialWebUI.Toolbar.RenderProcessGone";
constexpr char kHistogramToolbarRenderProcessGoneExceedingRecoveryLimit[] =
    "InitialWebUI.Toolbar.RenderProcessGoneExceedingRecoveryLimit";

// Helper to determine incremental size of displaying one more button. It
// includes `button_spacing` as long as there's already at least one button
// displayed.
int NextButtonWidth(int button_size,
                    int button_spacing,
                    int num_displayed_buttons) {
  if (num_displayed_buttons == 0) {
    return button_size;
  }
  return button_size + button_spacing;
}

WebUIToolbarUI* GetWebUIToolbarUIFromWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  content::WebUI* web_ui = web_contents->GetWebUI();
  if (!web_ui) {
    return nullptr;
  }
  auto* controller = web_ui->GetController();
  return controller ? controller->GetAs<WebUIToolbarUI>() : nullptr;
}

// Mirrors LabelButton::GetVisualState(): on platforms where inactive widgets
// make controls appear disabled (Mac), native toolbar buttons use
// kColorToolbarButtonIconInactive while the window isn't painted as active.
bool ShouldToolbarControlsAppearInactive(const views::Widget* widget) {
  return views::PlatformStyle::kInactiveWidgetControlsAppearDisabled &&
         widget && widget->ShouldViewsStyleFollowWidgetActivation() &&
         !widget->ShouldPaintAsActive();
}

}  // namespace

class WebUIToolbarInternalWebView : public views::WebView {
  METADATA_HEADER(WebUIToolbarInternalWebView, views::WebView)

 public:
  WebUIToolbarInternalWebView(content::BrowserContext* browser_context,
                              WebUIToolbarWebView* webui_toolbar_web_view)
      : views::WebView(browser_context),
        webui_toolbar_web_view_(webui_toolbar_web_view) {
    SetBackground(nullptr);
    SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
#if BUILDFLAG(IS_MAC)
    forwarder_ = std::make_unique<WebUIToolbarEventForwarder>(
        *webui_toolbar_web_view, *this);
    holder()->SetMouseEventFallback(forwarder_.get());
#endif
  }

  ~WebUIToolbarInternalWebView() override {
#if BUILDFLAG(IS_MAC)
    holder()->SetMouseEventFallback(nullptr);
#endif
  }

  // views::WebView:
  void PreHandleDragUpdate(const content::DropData& drop_data,
                           const gfx::PointF& client_pt) override {
    bool did_originate_from_renderer = drop_data.did_originate_from_renderer;
#if BUILDFLAG(IS_CHROMEOS)
    // On ChromeOS, drag origin provenance cannot be reliably distinguished
    // between OS-local and renderer sources (b/256022714). To ensure security
    // by default, all drags are conservatively treated as renderer-originated.
    did_originate_from_renderer = true;
#endif
    if (!did_originate_from_renderer && !drop_data.filenames.empty()) {
      cached_dragged_file_path_ = drop_data.filenames.front().path;
      cached_dragged_file_position_ = client_pt;
    } else {
      ClearCachedDraggedFile();
    }
    auto* drag_state =
        webui_toolbar::WebUIToolbarDragState::GetOrCreateForWebContents(
            web_contents());
    drag_state->set_drag_originated_from_renderer(did_originate_from_renderer);
    drag_state->set_drag_url(
        drop_data.url_infos.empty()
            ? std::nullopt
            : std::make_optional(drop_data.url_infos.front().url));
  }

  void PreHandleDragExit() override {
    ClearCachedDraggedFile();
    // Like the dragged file, the drag state is only valid while the drag is
    // over the toolbar, so that a later drop does not see stale data.
    web_contents()->RemoveUserData(
        webui_toolbar::WebUIToolbarDragState::UserDataKey());
  }

  bool CanDragEnter(content::WebContents* source,
                    const content::DropData& data,
                    blink::DragOperationsMask operations_allowed) override {
    // TODO(xtlsheep): We ideally want to block `javascript:` text drags over
    // the general toolbar area (showing a forbidden cursor) to prevent
    // self-XSS, while still allowing them to be dropped specifically into the
    // Omnibox (which securely sanitizes them). However, we cannot do this here
    // because `CanDragEnter` is evaluated when the cursor crosses the
    // WebContents boundary (the edge of the toolbar), at which point it is not
    // yet over the Omnibox. Furthermore, we cannot rely on the WebUI frontend
    // to selectively reject `javascript:` strings during the `dragover` event,
    // because HTML5 security prevents reading dataTransfer text content before
    // the actual `drop` event.
    //
    // As a compromise to allow the Omnibox to provide visual feedback
    // (highlighting) and accept external `javascript:` drops, we let all plain
    // text drops pass through here. This means dragging plain text over the
    // empty toolbar space will show an "allowed" cursor unless the WebUI
    // frontend overrides it (which it currently does for all plain text to show
    // a forbidden cursor by default).
    //
    // Security is still maintained because accidental drops in the empty
    // toolbar area are intercepted and safely discarded by
    // `WebUIToolbarDropNavigator::NavigateToDroppedText`, and drops into the
    // Omnibox are sanitized by `WebUIReadOnlyOmnibox::OnDropText`.
    return true;
  }

  void RendererUnresponsive(
      content::WebContents* source,
      content::RenderWidgetHost* render_widget_host,
      base::RepeatingClosure hang_monitor_restarter) override {
    // TODO(crbug.com/475397687): Consider using a more aggressive timeout to
    // trigger this.
    if (features::kWebUIReloadButtonRestartUnresponsive.Get()) {
      // Force shutting down the renderer process when the WebUI toolbar
      // is unresponsive. It will be restarted by the WebUIToolbarWebView.
      if (auto* process = render_widget_host->GetProcess()) {
        process->Shutdown(content::RESULT_CODE_KILLED);
      }
      return;
    }

    views::WebView::RendererUnresponsive(source, render_widget_host,
                                         std::move(hang_monitor_restarter));
  }

  bool HandleContextMenu(content::RenderFrameHost& render_frame_host,
                         const content::ContextMenuParams& params) override {
    gfx::Point point(params.x, params.y);
    views::View::ConvertPointToScreen(this, &point);
    webui_toolbar_web_view_->HandleOmniboxContextMenu(point, params.source_type,
                                                      params);
    // We handled this.
    return true;
  }

  void OnFocus() override {
    views::WebView::OnFocus();
    webui_toolbar_web_view_->OnInternalWebViewFocused();
  }

  void DraggableRegionsChanged(
      const std::vector<blink::mojom::DraggableRegionPtr>& regions,
      content::WebContents* contents) override {
    webui_toolbar_web_view_->SetDraggableRegion(
        gfx::DraggableRegionsToSkRegion(regions));
  }

  void OnBlur() override {
    views::WebView::OnBlur();
    webui_toolbar_web_view_->OnBlur();
  }

  // Matches Views toolbar behavior for the back/forward mouse buttons. Views
  // toolbar buttons only respond to left and middle clicks, so these events are
  // kept from the toolbar page entirely (otherwise its buttons would act on
  // them, e.g. reloading, or navigating in the button's direction rather than
  // the mouse button's).
  //
  // On Windows, the unhandled WM_XBUTTONUP over a Views toolbar reaches
  // DefWindowProc, which generates WM_APPCOMMAND, which the browser window
  // turns into IDC_BACK/IDC_FORWARD via WidgetDelegate::ExecuteWindowsCommand.
  // Content always marks WM_XBUTTON* events as handled (so DefWindowProc never
  // sees them), and its own fallback navigates this WebContents rather than the
  // active tab, so do the equivalent here. Other platforms do nothing for these
  // buttons over a Views toolbar.
  bool PreHandleMouseEvent(content::WebContents* source,
                           const blink::WebMouseEvent& event) override {
    using Button = blink::WebPointerProperties::Button;
    using Type = blink::WebInputEvent::Type;
    const bool is_back_forward_button =
        event.button == Button::kBack || event.button == Button::kForward;
    // Mouse moves while a button is held also carry `button`, so only consider
    // press/release.
    if (!is_back_forward_button || (event.GetType() != Type::kMouseDown &&
                                    event.GetType() != Type::kMouseUp)) {
      return views::WebView::PreHandleMouseEvent(source, event);
    }
#if BUILDFLAG(IS_WIN)
    if (event.GetType() == Type::kMouseUp) {
      if (views::Widget* widget = GetWidget();
          widget && widget->widget_delegate()) {
        widget->widget_delegate()->ExecuteWindowsCommand(
            event.button == Button::kBack ? APPCOMMAND_BROWSER_BACKWARD
                                          : APPCOMMAND_BROWSER_FORWARD);
      }
    }
#endif  // BUILDFLAG(IS_WIN)
    return true;
  }

#if BUILDFLAG(IS_MAC)
  void AddedToWidget() override {
    views::WebView::AddedToWidget();
    forwarder_->AddedToWidget();
  }

  void RemovedFromWidget() override {
    views::WebView::RemovedFromWidget();
    forwarder_->RemovedFromWidget();
  }
#endif

  std::optional<GURL> ConsumeDroppedUrl(const gfx::PointF& point) {
    std::optional<GURL> url;
    if (GetLocalBounds().Contains(gfx::ToRoundedPoint(point)) &&
        cached_dragged_file_position_.has_value() &&
        cached_dragged_file_path_.has_value()) {
      // Allow 1.0f DIP tolerance to account for floating-point differences.
      constexpr float kMaxAllowedDelta = 1.0f;
      const gfx::Vector2dF delta = *cached_dragged_file_position_ - point;
      if (std::abs(delta.x()) <= kMaxAllowedDelta &&
          std::abs(delta.y()) <= kMaxAllowedDelta) {
        url = net::FilePathToFileURL(*cached_dragged_file_path_);
      }
    }
    ClearCachedDraggedFile();
    return url;
  }

 private:
  void ClearCachedDraggedFile() {
    cached_dragged_file_path_.reset();
    cached_dragged_file_position_.reset();
  }

#if BUILDFLAG(IS_MAC)
  std::unique_ptr<WebUIToolbarEventForwarder> forwarder_;
#endif
  // owns `this` as a child view.
  raw_ptr<WebUIToolbarWebView> webui_toolbar_web_view_;
  std::optional<base::FilePath> cached_dragged_file_path_;
  std::optional<gfx::PointF> cached_dragged_file_position_;
};

BEGIN_METADATA(WebUIToolbarInternalWebView)
END_METADATA

namespace {

bool ShouldRestoreLocationBarFocusForTarget(
    toolbar_ui_api::mojom::FocusRequestTarget target) {
  switch (target) {
    case toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar:
    case toolbar_ui_api::mojom::FocusRequestTarget::kLocationBarUserInitiated:
    case toolbar_ui_api::mojom::FocusRequestTarget::kSearch:
      return true;
    case toolbar_ui_api::mojom::FocusRequestTarget::kUnspecified:
    // `kFirstFocusable` can land inside `<location-bar>` (e.g. when no
    // preceding toolbar buttons are focusable), so wait for the renderer to
    // report DOM focus after `focusFirst_()` runs.
    case toolbar_ui_api::mojom::FocusRequestTarget::kFirstFocusable:
    case toolbar_ui_api::mojom::FocusRequestTarget::kAppMenu:
    // The chips are in `<location-bar>`, but aren't the omnibox, so wait for
    // the renderer to report DOM focus once a chip has it.
    case toolbar_ui_api::mojom::FocusRequestTarget::kPermissionChips:
      return false;
  }
  NOTREACHED();
}

}  // namespace

WebUIToolbarWebView::WebUIToolbarWebView(
    BrowserWindowInterface* browser,
    chrome::BrowserCommandController* controller,
    std::unique_ptr<WebUILocationBar> location_bar,
    views::AccessiblePaneView* pane)
    : browser_(browser),
      controller_(controller),
      icon_table_(this),
      reload_control_(this),
      split_tabs_control_(this),
      home_control_(this),
      performance_intervention_control_(this),
      app_menu_control_(*this),
      battery_saver_control_(this),
      avatar_control_(this),
      media_control_(this),
      glic_control_(this),
      glic_actor_task_icon_control_(this),
      location_bar_(std::move(location_bar)),
      extensions_container_(this),
      back_control_(this, BackForwardButton::Direction::kBack),
      forward_control_(this, BackForwardButton::Direction::kForward),
      pinned_toolbar_actions_(this),
      overflow_button_(this, &pinned_toolbar_actions_),
      clock_(base::DefaultTickClock::GetInstance()),
      touch_ui_subscription_(ui::TouchUiController::Get()->RegisterCallback(
          base::BindRepeating(&WebUIToolbarWebView::OnTouchUiChanged,
                              base::Unretained(this)))),
      pane_(pane) {
  base::trace_event::EmitNamedTrigger("webui-toolbar-constructor");
  last_queued_state_.split_tabs_control_state =
      toolbar_ui_api::mojom::SplitTabsControlState::New();
  last_queued_state_.reload_control_state =
      toolbar_ui_api::mojom::ReloadControlState::New();
  last_queued_state_.home_control_state =
      toolbar_ui_api::mojom::HomeControlState::New();
  last_queued_state_.battery_saver_control_state =
      battery_saver_control_.CreateState();
  last_queued_state_.performance_intervention_control_state =
      toolbar_ui_api::mojom::PerformanceInterventionControlState::New();
  last_queued_state_.location_bar_state =
      toolbar_ui_api::mojom::LocationBarState::New();
  last_queued_state_.location_bar_state->omnibox_view_state =
      toolbar_ui_api::mojom::OmniboxViewState::New();
  last_queued_state_.location_bar_state->location_bar_flags =
      toolbar_ui_api::mojom::LocationBarFlags::New();
  last_queued_state_.location_bar_state->lhs_chips_state =
      toolbar_ui_api::mojom::LhsChipsState::New(
          toolbar_ui_api::mojom::SecurityChipState::New(
              toolbar_ui_api::IconHandle(),
              toolbar_ui_api::mojom::SecurityLevel::kNone,
              /*text=*/std::u16string(),
              /*tooltip=*/std::u16string(),
              toolbar_ui_api::mojom::SecurityChipAccessibilityState::New(
                  /*role=*/toolbar_ui_api::mojom::SecurityChipRole::kButton,
                  /*label=*/std::u16string(),
                  /*description=*/std::u16string()),
              /*is_clickable=*/false, /*is_text_dangerous=*/false,
              /*is_visible=*/true, /*is_context_menu_visible=*/false),
          /*activity_indicators=*/
          std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr>(),
          /*permission_dashboard=*/
          toolbar_ui_api::mojom::PermissionDashboardState::New(
              toolbar_ui_api::mojom::PermissionChipState::New(),
              toolbar_ui_api::mojom::PermissionChipState::New(),
              /*is_divider_visible=*/false));
  last_queued_state_.layout_constants_version = 0;
  last_queued_state_.touch_ui = ui::TouchUiController::Get()->touch_ui();
  last_queued_state_.back_forward_control_state = GetBackForwardState();
  last_queued_state_.app_menu_control_state = app_menu_control_.GetState();
  last_queued_state_.avatar_control_state =
      toolbar_ui_api::mojom::AvatarControlState::New();
  last_queued_state_.overflow_button_control_state =
      toolbar_ui_api::mojom::OverflowButtonControlState::New();
  last_queued_state_.media_control_state =
      toolbar_ui_api::mojom::MediaControlState::New();
  last_queued_state_.glic_button_state =
      toolbar_ui_api::mojom::GlicButtonState::New();
  last_queued_state_.glic_actor_task_icon_state =
      toolbar_ui_api::mojom::GlicActorTaskIconState::New();
  last_queued_state_.keyboard_navigable =
      webui_toolbar::IsKeyboardNavigableByDefault();

  SetLayoutManager(std::make_unique<views::FillLayout>());

  const GURL url(chrome::kChromeUIWebUIToolbarURL);
  Profile& contents_profile =
      webui::GetProfileForTopChromeWebUIContents(browser->GetProfile(), url);
  auto web_view =
      std::make_unique<WebUIToolbarInternalWebView>(&contents_profile, this);
  std::unique_ptr<content::WebContents> toolbar_contents;

  auto* manager = InitialWebUIManager::From(browser);
  if (manager) {
    toolbar_contents = manager->TakeToolbarContents();
  }
  if (toolbar_contents) {
    const bool pre_navigate =
        features::kWebUIReloadButtonPrewarmWebUIPreNavigate.Get();
    if (pre_navigate) {
      // Only set to `kPending` when the navigation is already done. Otherwise
      // the state remains `kUninitialized` and the navigation will happen in
      // `WebUIToolbarWebView::AddedToWidget()`.
      SetInitializationState(InitializationState::kPending);
      // When preload is not enabled, the `WebUIToolbarUI` init is done in
      // `WebUIToolbarWebView::DidFinishNavigation()`. If the pre-created
      // WebContents has already committed the WebUI before we installed the
      // observer, record that it has navigated so `ToolbarInitialized()` will
      // initialize it once the inner parts (e.g. location bar) are ready.
      // Note that `GetWebUIToolbarUIFromWebContents()` can already be non-null
      // as soon as `LoadURL()` starts when the initial RenderFrameHost shares
      // the WebUI SiteInstance, see the comments of `GetLastCommittedEntry()`,
      // so also check `!entry->IsInitialEntry()`.
      auto* entry = toolbar_contents->GetController().GetLastCommittedEntry();
      if (entry && !entry->IsInitialEntry() &&
          GetWebUIToolbarUIFromWebContents(toolbar_contents.get())) {
        is_webui_navigation_finished_ = true;
      }
    }
  } else {
    // The WebContents is created here rather than by `web_view`, so that it is
    // created for the initial WebUI.
    toolbar_contents = initial_webui::PrewarmHelper::CreateWebUIContents(
        contents_profile, url);
    InitialWebUIManager::ConfigureToolbarWebContents(toolbar_contents.get(),
                                                     browser);
    if (manager) {
      manager->ObserveToolbarForRefill(toolbar_contents.get());
    }
  }
  Observe(toolbar_contents.get());
  // A preloaded WebContents may have completed its one-shot first paint before
  // this view began observing it; seed the flag so AddedToWidget() does not
  // install a SurfaceSync deadline or visibility lock that would never clear.
  has_finished_first_non_empty_paint_ =
      toolbar_contents->CompletedFirstVisuallyNonEmptyPaint();
  web_view->SetOwnedWebContents(std::move(toolbar_contents));

  content::WebContents* web_contents = web_view->GetWebContents();
  if (web_contents) {
    views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
        web_contents, SK_ColorTRANSPARENT);
#if BUILDFLAG(IS_MAC)
    ChromeRenderWidgetHostViewMacDelegateOptions mac_delegate_options =
        ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults();
    mac_delegate_options.refuse_becoming_key_view = true;
    ChromeRenderWidgetHostViewMacDelegateOptions::Set(web_contents,
                                                      mac_delegate_options);
#endif  // BUILDFLAG(IS_MAC)
    WebUIToolbarUIDependencyProviderUserData::CreateForWebContents(web_contents,
                                                                   this);
    scoped_accessibility_mode_ =
        content::BrowserAccessibilityState::GetInstance()
            ->CreateScopedModeForWebContents(
                web_contents, ui::AXMode::kNativeAdaptedWebContents);
    // The BrowserWindowInterface is already attached to `web_contents` here
    // (either by `InitialWebUIManager` or `ConfigureToolbarWebContents()`), so
    // the dispatcher can resolve this window's metrics manager.
    InitialWebUIMetricsDispatcher::GetOrCreateForWebContents(web_contents)
        ->OnCreated();
  }

  // We must save the pointer to the WebView so we can load the URL after the
  // view is added to a widget.
  web_view_ = AddChildView(std::move(web_view));

  // The accessibility and tooltip attributes are handled by the WebUI.
  SetProperty(views::kElementIdentifierKey, kWebUIToolbarElementIdentifier);

  drop_navigator_ = std::make_unique<webui_toolbar::WebUIToolbarDropNavigator>(
      *browser, web_contents);

  // `controller` may be nullptr in unit tests.
  if (controller) {
    browser_controls_adapter_ =
        std::make_unique<browser_controls_api::BrowserControlsAdapterImpl>(
            browser, controller);
  }

  if (pane_) {
    pane_subscription_ = pane_->AddPaneFocusChangedCallback(
        base::BindRepeating(&WebUIToolbarWebView::OnPaneHasFocusChanged,
                            weak_ptr_factory_.GetWeakPtr()));
  }
}

WebUIToolbarWebView::~WebUIToolbarWebView() {
  DestroyWebContents();
}

void WebUIToolbarWebView::DestroyWebContents() {
  page_init_hold_for_testing_ = PageInitHoldState::kDestroyed;
  if (auto* ui = GetWebUIToolbarUI()) {
    ui->DependenciesDestroying();
  }
  if (web_contents()) {
    web_contents()->RemoveUserData(
        WebUIToolbarUIDependencyProviderUserData::UserDataKey());
  }
  if (web_view_) {
    // Resetting the WebContents in the child WebView immediately destroys the
    // owned WebContents unique_ptr and terminates its renderer process before
    // browser-side IPC services disconnect.
    web_view_->SetWebContents(nullptr);
  }
}

int WebUIToolbarWebView::GetLocationBarWidthForTesting() const {
  CHECK(location_bar_);
  ButtonOverflowInfo info;
  ComputeLayout(bounds().width(), &info);
  return info.location_bar_width;
}

void WebUIToolbarWebView::AddedToWidget() {
  CHECK(web_view_);

  focus_manager_observation_.Reset();
  if (views::FocusManager* focus_manager = GetFocusManager()) {
    focus_manager_observation_.Observe(focus_manager);
  }

  if (initialization_state_ == InitializationState::kUninitialized) {
    // Move to pending and load the initial URL for non-preloaded or
    // renderer-only preloaded toolbars.
    SetInitializationState(InitializationState::kPending);
    web_view_->LoadInitialURL(GURL(chrome::kChromeUIWebUIToolbarURL));
  }

  // Apply the SurfaceSync deadline and keep-visible lock after attaching to a
  // widget (so unbound prewarmed spares stay unaffected) and before
  // BrowserView::Show() can deliver pre-commit native occlusion. Both helpers
  // skip installation once first visually non-empty paint has completed, since
  // DidFirstVisuallyNonEmptyPaint() is one-shot and would never clear them.
  ApplyInitialSurfaceSyncDeadline();
  MaybeKeepPageVisibleUntilFirstPaint();

  // Initialize sub-controls exactly once when the view is first added to a
  // widget. Note that this may or may not be called after `OnPageInitialized()`
  // so we can't just rely on the initialization_state_ to decide if we want to
  // initialize these controls.
  if (!sub_controls_initialized_) {
    sub_controls_initialized_ = true;

    // Initialize the split tabs control early to determine its initial
    // visibility state (based on prefs/tab state) before the first layout. This
    // prevents layout shifts that would occur if we waited for
    // OnPageInitialized. This is safe because the split tabs control's Init()
    // doesn't need to push state to the WebUI.
    if (features::IsWebUISplitTabsButtonEnabled()) {
      split_tabs_control_.Init();
    }
    if (features::IsWebUIHomeButtonEnabled()) {
      home_control_.Init();
    }
    // Only show the Battery Saver button when it is not controlled by the OS.
    // On ChromeOS the battery icon in the shelf shows the same information.
    if (features::IsWebUIBatterySaverButtonEnabled() &&
        !performance_manager::user_tuning::IsBatterySaverModeManagedByOS()) {
      battery_saver_control_.Init();
    }
    if (features::IsWebUIPerformanceInterventionButtonEnabled()) {
      performance_intervention_control_.Init();
    }
    if (features::IsWebUIPinnedToolbarActionsEnabled()) {
      pinned_toolbar_actions_.Init();
    }
    if (features::IsWebUIGlicButtonEnabled() &&
        glic::GlicEnabling::IsProfileEligible(browser_->GetProfile())) {
      glic_control_.Init();
      if ((base::FeatureList::IsEnabled(features::kGlicActorUi) &&
           features::kGlicActorUiTaskIcon.Get()) ||
          glic::GetGlicProviderSpec(browser_->GetProfile())
              .SupportsFeature(glic::GlicFeature::kActivityHub)) {
        glic_actor_task_icon_control_.Init();
      }
    }
    // Do not initialize the extensions container in guest profiles (only
    // regular and incognito profiles host extensions), matching ToolbarView.
    if (features::IsWebUIExtensionsContainerEnabled() &&
        !browser_->GetProfile()->IsGuestSession()) {
      extensions_container_.Init(web_contents());
    }
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    if (features::IsWebUIMediaButtonEnabled()) {
      media_control_.Init();
    }
#endif

    // Safe-initialize page-dependent controls if the WebUI finished loading
    // early when the widget was still null during `OnPageInitialized()` due to
    // preloading.
    MaybeInitializePageDependentControls();
  }

  if constexpr (views::PlatformStyle::kInactiveWidgetControlsAppearDisabled) {
    paint_as_active_subscription_ =
        GetWidget()->RegisterPaintAsActiveChangedCallback(
            base::BindRepeating(&WebUIToolbarWebView::OnPaintAsActiveChanged,
                                base::Unretained(this)));
    OnPaintAsActiveChanged();
  }
}

void WebUIToolbarWebView::OnPaintAsActiveChanged() {
  const bool inactive = ShouldToolbarControlsAppearInactive(GetWidget());
  if (last_queued_state_.controls_appear_inactive != inactive) {
    last_queued_state_.controls_appear_inactive = inactive;
    // These icons are rendered by the browser, so they need updating.
    if (features::IsWebUIPinnedToolbarActionsEnabled()) {
      pinned_toolbar_actions_.OnControlsAppearInactiveChanged();
    }
    avatar_control_.OnControlsAppearInactiveChanged();
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::RemovedFromWidget() {
  focus_manager_observation_.Reset();
  paint_as_active_subscription_ = {};
}

void WebUIToolbarWebView::OnThemeChanged() {
  views::View::OnThemeChanged();
  if (features::IsWebUIAvatarButtonEnabled()) {
    UpdateProfileThemeColors(browser_, GetColorProvider());
    avatar_control_.UpdateIcon();
  }
  if (location_bar_) {
    location_bar_->OnThemeChanged();
  }
  if (features::IsWebUIPinnedToolbarActionsEnabled()) {
    pinned_toolbar_actions_.OnThemeChanged();
  }
  if (features::IsWebUIGlicButtonEnabled()) {
    glic_control_.OnThemeChanged();
  }
  extensions_container_.OnThemeChanged();
  icon_table_.OnThemeChanged();
  if (icon_table_.HasPendingUpdates()) {
    PostPushToolbarState();
  }
}

gfx::Size WebUIToolbarWebView::GetMinimumSize() const {
  // Calculate layout with a width of 0, which will return the minimum size.
  return ComputeLayout(views::SizeBound(0));
}

gfx::Size WebUIToolbarWebView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  // Calculate layout with unbounded width.
  return ComputeLayout(views::SizeBound());
}

void WebUIToolbarWebView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  UpdateButtonOverflowState();
}

void WebUIToolbarWebView::PreferredSizeChanged() {
  // Overflow state of buttons needs to be recomputed.
  UpdateButtonOverflowState();
  View::PreferredSizeChanged();
}

void WebUIToolbarWebView::OnBlur() {
  View::OnBlur();
  // Note: a pending focus request is deliberately not touched here. Blur is
  // often transient while the page is still initializing (focus cleared and
  // restored around widget activation, or around native focus changes on
  // Mac), so whether the request is stale is decided in `OnWillChangeFocus()`
  // and `MaybeFlushPendingFocusRequest()`.

  // Clear C++-cached sub-control focus state synchronously when the hosting
  // View loses focus rather than waiting for an async WebUI focusout IPC.
  app_menu_control_.SetFocused(false);
  if (location_bar_) {
    location_bar_->OnBlur();
  }
}

void WebUIToolbarWebView::OnWillChangeFocus(views::View* focused_before,
                                            views::View* focused_now) {
  // Ignore `ClearFocus()` / `StoreFocusedView()` (`focused_now == nullptr`)
  // and the focus change initiated by `OnFocusRequested()` itself. Otherwise:
  // - If some other view is gaining focus (`focused_now != web_view_`), a
  //   pending request for `web_view_` has been superseded.
  // - If `web_view_` is gaining focus (`focused_now == web_view_`), it is only
  //   fulfilling a pending request if `web_view_` was waiting as the stored
  //   focus view. `OnWillChangeFocus()` runs before
  //   `FocusManager::SetFocusedViewWithReason()` overwrites the stored focus
  //   view with `focused_now`, so if `GetStoredFocusView() != web_view_` here,
  //   something else replaced or cleared the stored focus view while
  //   `web_view_` was unfocused (e.g. another view called `RequestFocus()` on
  //   an inactive widget) and this is an unrelated later focus (such as a user
  //   click). Drop the stale request before `OnInternalWebViewFocused()` runs.
  if (!pending_focus_request_ || in_focus_request_ || !focused_now) {
    return;
  }
  views::FocusManager* focus_manager = GetFocusManager();
  if (focused_now != web_view_ || !focus_manager ||
      focus_manager->GetStoredFocusView() != web_view_) {
    pending_focus_request_.reset();
  }
}

void WebUIToolbarWebView::OnKeyboardAccessibleChanged(
    bool keyboard_accessible) {
  OnKeyboardNavigableMaybeChanged();
}

void WebUIToolbarWebView::HandleContextMenu(
    toolbar_ui_api::mojom::ContextMenuType menu_type,
    const gfx::RectF& bounds_in_css_pixels,
    ui::mojom::MenuSourceType source,
    std::optional<uint32_t> show_menu_token) {
  EnsureWidgetActive();
  gfx::Rect screen_rect =
      ConvertBoundsFromCssPixelsToScreenCoords(bounds_in_css_pixels);

  switch (menu_type) {
    case toolbar_ui_api::mojom::ContextMenuType::kBack:
      back_control_.HandleContextMenu(GetWidget(), screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kForward:
      forward_control_.HandleContextMenu(GetWidget(), screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kReload:
      reload_control_.HandleContextMenu(GetWidget(), screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kSplitTabsAction:
    case toolbar_ui_api::mojom::ContextMenuType::kSplitTabsContext:
      split_tabs_control_.HandleContextMenu(menu_type, screen_rect, source,
                                            show_menu_token);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kHome:
      home_control_.HandleContextMenu(screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kBatterySaver:
      battery_saver_control_.ShowBubble(screen_rect);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kMedia:
      media_control_.HandleContextMenu(screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionNewIncognitoWindow:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowPasswordsBubbleOrPage:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowPaymentsBubbleOrPage:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowAddressesBubbleOrPage:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowBookmarks:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowReadingList:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowHistoryCluster:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowDownloads:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionClearBrowsingData:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionPrint:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowLensOverlayResults:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowTranslate:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionQrCodeGenerator:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionRouteMedia:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowReadAnything:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionCopyUrl:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSendTabToSelf:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTaskManager:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionDevTools:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTabSearch:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowContextualTasks:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSidePanelShowLens:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowAboutThisSite:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowCustomizeChrome:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowShoppingInsights:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowMerchantTrust:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowAiOverlayDialog:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTtcToolbar:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionGlicSmartSelection:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowChromeLabs:
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSidePanelShowGlic:
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowTabsFromOtherDevices:
      pinned_toolbar_actions_.HandleContextMenu(menu_type, screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kAppMenu:
      app_menu_control_.HandleContextMenu(screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kGlic:
      glic_control_.HandleContextMenu(screen_rect, source);
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kUnspecified:
      NOTREACHED() << "Unexpected ContextMenuType::kUnspecified.";
  }
}

void WebUIToolbarWebView::ShowOverflowMenu(
    std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
    const gfx::RectF& bounds_in_css_pixels,
    ui::mojom::MenuSourceType source,
    toolbar_ui_api::mojom::ToolbarUIService::ShowOverflowMenuCallback
        callback) {
  EnsureWidgetActive();
  base::RecordAction(
      base::UserMetricsAction("ResponsiveToolbar.OverflowButtonActivated"));
  overflow_button_.ShowOverflowMenu(
      controls, ConvertBoundsFromCssPixelsToScreenCoords(bounds_in_css_pixels),
      source, std::move(callback));
}

void WebUIToolbarWebView::ShowContentSettingsBubble(
    ::toolbar_ui_api::mojom::ContentSettingImageType type,
    bool is_pointer_interaction,
    toolbar_ui_api::ToolbarUIService::ShowContentSettingsBubbleCallback
        callback) {
  if (location_bar_) {
    location_bar_->content_setting_image_control().ShowContentSettingsBubble(
        type, is_pointer_interaction, std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("WebUIToolbarWebView: cannot create bubble without "
                           "location_bar_ for type: %d",
                           static_cast<int32_t>(type)))));
  }
}

void WebUIToolbarWebView::OnContentSettingImagePointerDown(
    ::toolbar_ui_api::mojom::ContentSettingImageType type) {
  if (location_bar_) {
    location_bar_->content_setting_image_control()
        .OnContentSettingImagePointerDown(type);
  }
}


void WebUIToolbarWebView::OnPageActionClick(
    ::toolbar_ui_api::mojom::PageActionId action_id,
    ::toolbar_ui_api::mojom::PageActionTrigger trigger,
    ::toolbar_ui_api::mojom::ToolbarUIService::OnPageActionClickCallback
        callback) {
  if (location_bar_) {
    location_bar_->page_action_control().OnPageActionClick(action_id, trigger,
                                                           std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("WebUIToolbarWebView: cannot click page action "
                           "(action_id=%d, trigger=%d) without location_bar_",
                           static_cast<int>(action_id),
                           static_cast<int>(trigger)))));
  }
}

void WebUIToolbarWebView::OnPageActionChipShowingChanged(
    ::toolbar_ui_api::mojom::PageActionId action_id,
    bool is_showing,
    ::toolbar_ui_api::mojom::ToolbarUIService::
        OnPageActionChipShowingChangedCallback callback) {
  if (location_bar_) {
    location_bar_->page_action_control().OnPageActionChipShowingChanged(
        action_id, is_showing, std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("WebUIToolbarWebView: cannot change page action "
                           "chip showing (action_id=%d) without location_bar_",
                           static_cast<int>(action_id)))));
  }
}

void WebUIToolbarWebView::MaybeInitializePageDependentControls() {
  if (!GetWidget() ||
      initialization_state_ != InitializationState::kInitialized) {
    return;
  }
  if (features::IsWebUIReloadButtonEnabled() &&
      !reload_control_.is_initialized()) {
    reload_control_.Init();
  }
  if (features::IsWebUIAvatarButtonEnabled() &&
      !avatar_control_.is_initialized()) {
    avatar_control_.Initialize();
  }
}

void WebUIToolbarWebView::OnPageInitialized() {
  switch (page_init_hold_for_testing_) {
    case PageInitHoldState::kNotHeld:
      break;
    case PageInitHoldState::kAwaitingPageInit:
    case PageInitHoldState::kPageInitHeld:
      page_init_hold_for_testing_ = PageInitHoldState::kPageInitHeld;
      return;
    case PageInitHoldState::kDestroyed:
      return;
  }

  SetInitializationState(InitializationState::kInitialized);
  MaybeInitializePageDependentControls();

  MaybeFlushPendingFocusRequest();

  if (auto* manager = InitialWebUIManager::From(browser_)) {
    manager->OnWebUIToolbarLoaded();
  }
}

void WebUIToolbarWebView::InvokePinnedToolbarAction(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id) {
  pinned_toolbar_actions_.Invoke(action_id);
}

void WebUIToolbarWebView::MovePinnedToolbarAction(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id,
    int32_t target_index) {
  if (std::optional<actions::ActionId> id =
          webui_toolbar::PinnedToolbarActionToActionId(action_id)) {
    pinned_toolbar_actions_.MovePinnedAction(*id, target_index);
  }
}

void WebUIToolbarWebView::MovePinnedToolbarActionBy(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id,
    int32_t delta) {
  if (std::optional<actions::ActionId> id =
          webui_toolbar::PinnedToolbarActionToActionId(action_id)) {
    pinned_toolbar_actions_.MovePinnedActionBy(*id, delta);
  }
}

void WebUIToolbarWebView::MoveExtensionAction(const std::string& extension_id,
                                              int32_t target_index) {
  extensions_container_.MoveExtension(extension_id, target_index);
}

void WebUIToolbarWebView::MoveExtensionActionBy(const std::string& extension_id,
                                                int32_t delta) {
  extensions_container_.MoveExtensionBy(extension_id, delta);
}

base::expected<std::monostate, mojo_base::mojom::ErrorPtr>
WebUIToolbarWebView::OnOmniboxAction(
    toolbar_ui_api::mojom::OmniboxActionPtr action) {
  if (location_bar_) {
    return location_bar_->OnOmniboxAction(std::move(action));
  } else {
    return base::unexpected(mojo_base::mojom::Error::New(
        Code::kFailedPrecondition,
        "WebUIToolbarWebView: null location_bar_ for OnOmniboxAction"));
  }
}

void WebUIToolbarWebView::ShowAvatarMenu() {
  avatar_control_.ButtonPressed(/*is_source_accelerator=*/false);
}

void WebUIToolbarWebView::SetAvatarButtonHovered(bool hovered) {
  avatar_control_.SetAvatarButtonHovered(hovered);
}

void WebUIToolbarWebView::SetAvatarButtonFocused(bool focused) {
  avatar_control_.SetAvatarButtonFocused(focused);
}

void WebUIToolbarWebView::SetAvatarButtonIPHPromoShowing(bool showing) {
  avatar_control_.NotifyIPHPromoChanged(showing);
}

void WebUIToolbarWebView::OnAppMenuFocusChanged(bool focused) {
  if (focused && (!web_view_ || !web_view_->HasFocus())) {
    return;
  }
  app_menu_control_.SetFocused(focused);
}

void WebUIToolbarWebView::ExecuteExtensionAction(
    extensions_bar::mojom::ExtensionActionIdPtr id) {
  extensions_container_.ExecuteUserAction(std::move(id));
}

void WebUIToolbarWebView::ShowExtensionContextMenu(
    extensions_bar::mojom::ExtensionActionIdPtr id,
    ui::mojom::MenuSourceType source) {
  EnsureWidgetActive();
  extensions_container_.ShowContextMenu(source, std::move(id));
}

void WebUIToolbarWebView::UpdateExtensionHoverCard(
    const std::optional<std::string>& extension_id,
    toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) {
  extensions_container_.UpdateHoverCard(extension_id, update_type);
}

base::expected<toolbar_ui_api::mojom::AdjustOmniboxTextForCopyResultPtr,
               mojo_base::mojom::ErrorPtr>
WebUIToolbarWebView::AdjustOmniboxTextForCopy(const std::u16string& text,
                                              int32_t selection_start) {
  std::u16string text16 = text;
  GURL url;
  bool write_url = false;

  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser_)->GetLocationBar();
  if (location_bar) {
    OmniboxController* controller = location_bar->GetOmniboxController();
    if (controller && controller->edit_model()) {
      controller->edit_model()->AdjustTextForCopy(selection_start, &text16,
                                                  &url, &write_url);
    }
  }

  auto result = toolbar_ui_api::mojom::AdjustOmniboxTextForCopyResult::New();
  result->adjusted_text = text16;
  if (write_url) {
    result->adjusted_url = url;

    std::u16string page_title;
    if (location_bar) {
      content::WebContents* web_contents = location_bar->GetWebContents();
      if (web_contents) {
        page_title = web_contents->GetTitle();
      }
    }
    if (page_title.empty()) {
      page_title = base::UTF8ToUTF16(url.spec());
    }
    result->page_title = std::move(page_title);
  } else {
    result->adjusted_url = std::nullopt;
    result->page_title = std::nullopt;
  }
  return result;
}

void WebUIToolbarWebView::OnPerformanceInterventionButtonClicked() {
  performance_intervention_control_.OnClicked();
}

void WebUIToolbarWebView::OnMediaButtonClicked() {
  media_control_.OnClicked();
}

void WebUIToolbarWebView::OnGlicButtonClicked() {
  glic_control_.OnClicked();
}

void WebUIToolbarWebView::OnGlicActorTaskIconClicked() {
  glic_actor_task_icon_control_.OnClicked();
}

ReloadControl* WebUIToolbarWebView::GetReloadControl() {
  return &reload_control_;
}

AvatarToolbarButtonInterface*
WebUIToolbarWebView::GetAvatarToolbarButtonInterface() {
  return &avatar_control_;
}

MediaToolbarButton* WebUIToolbarWebView::GetMediaToolbarButton() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (features::IsWebUIMediaButtonEnabled()) {
    return &media_control_;
  }
#endif
  return nullptr;
}

ExtensionsContainerViews* WebUIToolbarWebView::extensions_container_views() {
  return extensions_container_.extensions_container();
}

BrowserWindowInterface* WebUIToolbarWebView::GetBrowser() {
  return browser_;
}

chrome::BrowserCommandController* WebUIToolbarWebView::GetCommandController() {
  return controller_;
}

views::View* WebUIToolbarWebView::GetView() {
  return this;
}

views::View* WebUIToolbarWebView::GetInternalWebView() {
  return web_view_.get();
}

content::WebContents* WebUIToolbarWebView::GetWebContents() {
  return web_view_->web_contents();
}

void WebUIToolbarWebView::AnnounceAlert(const std::u16string& announcement) {
  GetViewAccessibility().AnnounceAlert(announcement);
}

webui_toolbar::IconTable& WebUIToolbarWebView::GetIconTable() {
  return icon_table_;
}

void WebUIToolbarWebView::OnPreferredSizeChanged() {
  PreferredSizeChanged();
}

const toolbar_ui_api::mojom::ToolbarState& WebUIToolbarWebView::GetState()
    const {
  return last_queued_state_;
}

base::WeakPtr<WebUIToolbarUI::DependencyProvider>
WebUIToolbarWebView::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

browser_controls_api::BrowserControlsService::BrowserControlsServiceDelegate*
WebUIToolbarWebView::GetBrowserControlsDelegate() {
  return this;
}

toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate*
WebUIToolbarWebView::GetToolbarUIServiceDelegate() {
  return this;
}

std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher>
WebUIToolbarWebView::GetToolbarStateFetcher() {
  return std::make_unique<toolbar_ui_api::ToolbarStateFetcherImpl>(
      base::BindRepeating(&WebUIToolbarWebView::GetToolbarState,
                          base::Unretained(this)));
}

std::unique_ptr<toolbar_ui_api::IconTableFetcher>
WebUIToolbarWebView::GetIconTableFetcher() {
  return icon_table_.MakeIconTableFetcher();
}

CommandUpdater* WebUIToolbarWebView::GetCommandUpdater() {
  return controller_;
}

OmniboxController* WebUIToolbarWebView::GetOmniboxController() {
  return location_bar_ ? location_bar_->GetOmniboxController() : nullptr;
}

toolbar_ui_api::mojom::ToolbarStatePtr WebUIToolbarWebView::GetToolbarState() {
  return last_queued_state_.Clone();
}

void WebUIToolbarWebView::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  if (!navigation_handle->IsSameDocument() && location_bar_) {
    location_bar_->SetDomFocusWithin(
        toolbar_ui_api::mojom::LocationBarFocusWithin::kNone);
  }
}

void WebUIToolbarWebView::ToolbarInitialized() {
  is_toolbar_initialized_ = true;
  MaybeInitWebUI();
}

void WebUIToolbarWebView::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }

  // Reset initialization state on cross-document commit rather than at
  // navigation start so aborted navigations cannot leave the live document in
  // `kPending` (or lose a held `kPageInitHeld`). This covers reloads starting
  // from `kInitialized` as well as reloads starting while `kPending` where a
  // late `OnPageInitialized()` from the previous document arrives before
  // commit; see crbug.com/599073043#comment5.
  if (!navigation_handle->IsSameDocument()) {
    ResetInitializationForNewDocument();
  }

  is_webui_navigation_finished_ = true;
  MaybeInitWebUI();
}

void WebUIToolbarWebView::MaybeInitWebUI() {
  if (!is_toolbar_initialized_ || !is_webui_navigation_finished_) {
    return;
  }

  auto* web_contents = web_view_->GetWebContents();
  if (!web_contents) {
    return;
  }

  auto* bwi = webui::GetBrowserWindowInterface(web_contents);
  if (!bwi) {
    LOG(WARNING) << "browser is shutting down, aborting Init()";
    return;
  }

  // Devtools navigates to about:blank when doing a "reload" in performance
  // tracing.
  if (base::FeatureList::IsEnabled(features::kDebugTopChromeWebUI) &&
      web_contents->GetLastCommittedURL().IsAboutBlank()) {
    return;
  }

  auto* ui = GetWebUIToolbarUI();
  CHECK(ui) << "Could not find the web ui for the toolbar";
  if (ui->is_initialized()) {
    return;
  }
  ui->Init(this);
}

void WebUIToolbarWebView::SetIsMaximizedOrFullscreen(
    bool maximized_or_fullscreen) {
  if (maximized_or_fullscreen == window_is_maximized_or_fullscreen_) {
    return;
  }
  window_is_maximized_or_fullscreen_ = maximized_or_fullscreen;
  OnBackForwardStateChanged();
}

void WebUIToolbarWebView::SetBackForwardEnabled(int command_id, bool enabled) {
  if (command_id == IDC_BACK) {
    back_control_.SetEnabled(enabled);
  } else {
    forward_control_.SetEnabled(enabled);
  }
}

void WebUIToolbarWebView::SetForwardVisible(bool visible) {
  forward_control_.SetIsPinned(visible);
}

void WebUIToolbarWebView::DidFirstVisuallyNonEmptyPaint() {
  has_finished_first_non_empty_paint_ = true;
  if (did_first_non_empty_paint_callback_) {
    std::move(did_first_non_empty_paint_callback_).Run();
  }

  // Reset infinite deadline for toolbar and main content views.
  if (base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync)) {
    SetSurfaceSyncDeadline(std::nullopt);
  }
  // Blink fires this callback after the first non-empty frame is presented, so
  // releasing `keep_page_visible_` here lets an occluded window hide the
  // toolbar renderer immediately without racing presentation.
  keep_page_visible_.RunAndReset();
}

void WebUIToolbarWebView::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  ResetInitializationForNewDocument();
  // The reported draggable area and DOM focus state are stale once the renderer
  // is gone; they are reported again once the WebUI is reloaded.
  draggable_region_.reset();
  if (location_bar_) {
    location_bar_->SetDomFocusWithin(
        toolbar_ui_api::mojom::LocationBarFocusWithin::kNone);
  }

  // TODO(crbug.com/474228715): update the enum definition from
  // //base/process/kill.h to be a enum class, and add IFTTT lint.
  base::UmaHistogramEnumeration(kHistogramToolbarRenderProcessGone, status,
                                base::TERMINATION_STATUS_MAX_ENUM);

  // No recovery if it's a normal termination.
  if (status == base::TERMINATION_STATUS_NORMAL_TERMINATION ||
      status == base::TERMINATION_STATUS_STILL_RUNNING) {
    return;
  }

  // Do not recover if the browser is shutting down.
  if (browser_shutdown::IsTryingToQuit()) {
    return;
  }

  // Do not recover if the browser is closing.
  if (browser_->capabilities() &&
      browser_->capabilities()->IsAttemptingToCloseBrowser()) {
    return;
  }

  if (auto* metrics_manager =
          InitialWebUIWindowMetricsManager::From(browser_)) {
    metrics_manager->OnReloadButtonRenderProcessGone();
  }

  // Reset the crash count if when the reset interval is reached.
  if (clock_->NowTicks() - last_crash_time_ >=
      features::kWebUIReloadButtonCrashRecoverResetInterval.Get()) {
    crash_count_ = 0;
  }

  last_crash_time_ = clock_->NowTicks();

  if (++crash_count_ <=
      base::checked_cast<uint32_t>(
          features::kWebUIReloadButtonMaxCrashRecoveryTimes.Get())) {
    // TODO(crbug.com/474228715): keep the previous rendered pixels when the
    // WebUI toolbar crashed so there is no visual glitch during recovery.

    // PostTask to avoid re-entrancy into RenderProcessHost during its death.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &WebUIToolbarWebView::RecoverFromRendererCrashOrUnresponsiveness,
            weak_ptr_factory_.GetWeakPtr()));
  } else {
    // TODO(crbug.com/474228715): if the crash_count exceeds the threshold, we
    // should consider fall back to the C++ view.
    base::UmaHistogramBoolean(
        kHistogramToolbarRenderProcessGoneExceedingRecoveryLimit, true);
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            &WebUIToolbarWebView::RecoverFromRendererCrashOrUnresponsiveness,
            weak_ptr_factory_.GetWeakPtr()),
        features::kWebUIReloadButtonCrashRecoverRetryInterval.Get());
  }
}

bool WebUIToolbarWebView::IsOverflowed(
    ui::ElementIdentifier identifier,
    const views::ProposedLayout* proposed_layout) const {
  // This may be called for elements not handled by the WebUIToolbar, in the
  // case an element is not added to the Views toolbar, either, so default to
  // returning false.
  //
  // The other ToolbarController::WebUIToolbarControllerDelegate methods that
  // take identifiers do not need this check, since they're only called for
  // items that are on the overflow menu, so this must have previously returned
  // true, or there's a Views element that should have short-circuited those
  // calls.
  if (identifier != kToolbarForwardButtonElementId &&
      identifier != kToolbarHomeButtonElementId) {
    return false;
  }

  // If there's no proposed layout, check actual element state.
  if (!proposed_layout) {
    // Note that there's no need to check if the relevant control is pinned. If
    // it's not pinned, `is_overflowed` would have been set to false.
    if (identifier == kToolbarForwardButtonElementId) {
      return forward_control_.is_overflowed();
    } else if (identifier == kToolbarHomeButtonElementId) {
      return home_control_.is_overflowed();
    }
    NOTREACHED();
  }

  // Otherwise, compute putative overflow state of specified element, given
  // WebUI toolbar width in the proposed layout.
  ButtonOverflowInfo button_overflow_info;
  ComputeLayout(proposed_layout->GetLayoutFor(this)->bounds.width(),
                &button_overflow_info);
  if (identifier == kToolbarForwardButtonElementId) {
    return button_overflow_info.is_forward_button_overflowed;
  } else if (identifier == kToolbarHomeButtonElementId) {
    return button_overflow_info.is_home_button_overflowed;
  }
  NOTREACHED();
}

bool WebUIToolbarWebView::IsEnabled(ui::ElementIdentifier identifier) const {
  if (identifier == kToolbarForwardButtonElementId) {
    return forward_control_.is_enabled();
  } else if (identifier == kToolbarHomeButtonElementId) {
    // Home button can't be disabled.
    return true;
  }

  // This should only be called for buttons that are on the overflow menu, and
  // are being handled by the WebUI toolbar.
  NOTREACHED();
}

void WebUIToolbarWebView::OverflowButtonClicked(
    ui::ElementIdentifier identifier) {
  // For better or for worse, ignoring modifiers and instead doing everything in
  // the current tab matches the Views overflow menu behavior.
  if (identifier == kToolbarForwardButtonElementId) {
    browser_controls_adapter_->Forward(
        ui::mojom::WindowOpenDisposition::kCurrentTab);
    return;
  } else if (identifier == kToolbarHomeButtonElementId) {
    browser_controls_adapter_->NavigateHome(
        ui::mojom::WindowOpenDisposition::kCurrentTab);
    return;
  } else if (identifier == kToolbarSplitTabsToolbarButtonElementId) {
    split_tabs_control_.HandleContextMenuOverflowClick();
    return;
  } else if (identifier == kToolbarBatterySaverButtonElementId) {
    battery_saver_control_.ShowBubble();
    return;
  } else if (identifier == kToolbarMediaButtonElementId) {
    media_control_.OnClicked();
    return;
  } else if (identifier == kToolbarAvatarButtonElementId) {
    // Bubbles anchored to the button (such as the profile menu) make it
    // visible before showing.
    avatar_control_.ButtonPressed(/*is_source_accelerator=*/false);
    return;
  }
  NOTREACHED();
}

const ui::ColorProvider* WebUIToolbarWebView::GetColorProvider() const {
  return views::View::GetColorProvider();
}

float WebUIToolbarWebView::GetScaleFactor() const {
  if (auto* ui = web_view_->web_contents()->GetWebUI()) {
    return ui->GetDeviceScaleFactor();
  }
  return 1.0f;
}

views::FlexSpecification WebUIToolbarWebView::GetFlexSpecification(
    int navigation_button_flex_order,
    int location_bar_flex_order) {
  // If the all controls are using WebUI, don't need to integrate with the Views
  // overflow logic, and flex orders don't really make any sense, so this method
  // should not be called. Instead, the caller should set a basic
  // FlexSpecification itself.
  CHECK(!is_webui_toolbar_fully_enabled_);

  // This is the base flex rule when using the lowest order / highest priority
  // for the WebUIToolbarWebView. If there's enough space for all the highest
  // priority controls, then we'll switch to the lower priority flex rule for
  // the entire toolbar, and use a bound FlexRuleLayout call that forces the
  // higher priority controls to be displayed.
  const auto base_flex_rule = base::BindRepeating(
      &WebUIToolbarWebView::FlexLayoutRule, base::Unretained(this),
      /*force_location_bar=*/false);

  // If not handling the location bar, use the base FlexLayoutRule with the
  // navigation button order for the entire toolbar.
  if (!location_bar_) {
    return views::FlexSpecification(base_flex_rule)
        .WithOrder(navigation_button_flex_order);
  }

  std::vector<views::RuleAndPredicate> rules_and_predicates;
  // If RuleEnabledPredicate() determines there's not enough room to display
  // the entire location bar, give the WebUI toolbar the location bar's higher
  // priority, and use the default FlexLayoutRule, to provide the location bar
  // what space we can.
  rules_and_predicates.emplace_back(
      location_bar_flex_order, base_flex_rule,
      base::BindRepeating(&WebUIToolbarWebView::RuleEnabledPredicate,
                          base::Unretained(this), location_bar_flex_order));
  // If there is enough room for the location bar, use a flex layout rule that
  // always displays the location bar, and use the navigation buttons' lower
  // priority for the WebUI toolbar. The buttons will be displayed, if there's
  // enough space at that lower priority.
  rules_and_predicates.emplace_back(
      navigation_button_flex_order,
      base::BindRepeating(&WebUIToolbarWebView::FlexLayoutRule,
                          base::Unretained(this),
                          /*force_location_bar=*/true),
      views::RuleEnabledPredicate());
  return views::FlexSpecification(std::move(rules_and_predicates));
}

void WebUIToolbarWebView::FocusFirstFocusable() {
  RequestFocusForTarget(
      pane_, toolbar_ui_api::mojom::FocusRequestTarget::kFirstFocusable);
}

void WebUIToolbarWebView::AdjustForPaneFocus() {
  if (GetFocusManager()->GetFocusedView() == web_view_) {
    if (location_bar_) {
      location_bar_->FocusLocation(/*is_user_initiated=*/true,
                                   /*clear_focus_if_failed=*/false);
    }
  }
}

void WebUIToolbarWebView::RecoverFromRendererCrashOrUnresponsiveness() {
  CHECK(web_view_);
  // Note that in some cases the WebView might have been recovered already (e.g.
  // when the user triggers a reload from the devtools), however we will just
  // continue with the reload anyway.
  web_view_->web_contents()->GetController().Reload(content::ReloadType::NORMAL,
                                                    /*check_for_repost=*/false);
}

void WebUIToolbarWebView::SetInitializationState(
    InitializationState new_state) {
  using State = WebUIToolbarWebView::InitializationState;
  static const base::NoDestructor<base::StateTransitions<State>> transitions(
      base::StateTransitions<State>({
          {State::kUninitialized, {State::kPending}},
          {State::kPending, {State::kInitialized}},
          {State::kInitialized, {State::kPending}},
      }));
  CHECK(transitions->IsTransitionValid(initialization_state_, new_state))
      << "from " << static_cast<int>(initialization_state_) << " to "
      << static_cast<int>(new_state);
  initialization_state_ = new_state;
}

void WebUIToolbarWebView::ResetInitializationForNewDocument() {
  if (page_init_hold_for_testing_ == PageInitHoldState::kPageInitHeld) {
    page_init_hold_for_testing_ = PageInitHoldState::kAwaitingPageInit;
  }
  if (initialization_state_ == InitializationState::kInitialized) {
    SetInitializationState(InitializationState::kPending);
  }
}

void WebUIToolbarWebView::SetSurfaceSyncDeadline(
    std::optional<uint32_t> deadline_in_frames) {
  if (auto* rwhv = web_view_->web_contents()->GetRenderWidgetHostView()) {
    rwhv->SetForceSpecifiedDeadline(deadline_in_frames);
  }
  // When per-dependency deadlines are enabled, the toolbar and active tab
  // surfaces have independent deadlines. We do not need to impose the
  // toolbar's deadline on the active web contents tab.
  if (!features::UsePerDependencyDeadlines()) {
    if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser_)) {
      if (auto* active_contents = browser_view->GetActiveWebContents()) {
        if (auto* main_rwhv = active_contents->GetRenderWidgetHostView()) {
          main_rwhv->SetForceSpecifiedDeadline(deadline_in_frames);
        }
      }
    }
  }
}

void WebUIToolbarWebView::ApplyInitialSurfaceSyncDeadline() {
  if (base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync) &&
      !has_finished_first_non_empty_paint_) {
    size_t frames_param =
        blink::features::kInitialWebUISurfaceSyncDeadlineInFrames.Get();
    uint32_t frames = frames_param == std::numeric_limits<size_t>::max()
                          ? std::numeric_limits<uint32_t>::max()
                          : base::checked_cast<uint32_t>(frames_param);
    SetSurfaceSyncDeadline(frames);
  }
}

void WebUIToolbarWebView::MaybeKeepPageVisibleUntilFirstPaint() {
  if (features::kWebUIReloadButtonKeepVisibleUntilPaint.Get() &&
      !has_finished_first_non_empty_paint_ && !keep_page_visible_ &&
      web_view_ && web_view_->web_contents()) {
    keep_page_visible_ = web_view_->web_contents()->KeepPageVisible();
  }
}

void WebUIToolbarWebView::SetDidFirstNonEmptyPaintCallbackForTesting(
    base::OnceClosure callback) {
  if (callback.is_null()) {
    return;
  }
  if (has_finished_first_non_empty_paint_) {
    std::move(callback).Run();
    return;
  }
  did_first_non_empty_paint_callback_ = std::move(callback);
}

base::ScopedClosureRunner WebUIToolbarWebView::SetTickClockForTesting(
    const base::TickClock* clock) {
  CHECK(clock);
  CHECK_EQ(clock_, base::DefaultTickClock::GetInstance());
  clock_ = clock;
  return base::ScopedClosureRunner(base::BindOnce(
      [](base::WeakPtr<WebUIToolbarWebView> self) {
        if (self) {
          self->clock_ = base::DefaultTickClock::GetInstance();
        }
      },
      weak_ptr_factory_.GetWeakPtr()));
}

views::WebView* WebUIToolbarWebView::GetWebViewForTesting() {
  return web_view_;
}

base::ScopedClosureRunner
WebUIToolbarWebView::HoldPageInitializationForTesting() {
  CHECK_EQ(page_init_hold_for_testing_, PageInitHoldState::kNotHeld);
  CHECK_NE(initialization_state_, InitializationState::kInitialized);
  page_init_hold_for_testing_ = PageInitHoldState::kAwaitingPageInit;
  return base::ScopedClosureRunner(base::BindOnce(
      &WebUIToolbarWebView::ReleaseHeldPageInitializationForTesting,
      weak_ptr_factory_.GetWeakPtr()));
}

void WebUIToolbarWebView::ReleaseHeldPageInitializationForTesting() {
  if (page_init_hold_for_testing_ == PageInitHoldState::kDestroyed) {
    return;
  }
  if (std::exchange(page_init_hold_for_testing_, PageInitHoldState::kNotHeld) ==
      PageInitHoldState::kPageInitHeld) {
    CHECK(web_contents());
    OnPageInitialized();
  }
}

WebUIToolbarUI* WebUIToolbarWebView::GetWebUIToolbarUI() const {
  // web_contents() is const-safe and automatically returns nullptr
  // when the observed WebContents begins destruction.
  return GetWebUIToolbarUIFromWebContents(web_contents());
}

void WebUIToolbarWebView::PermitLaunchUrl() {
  ExternalProtocolHandler::PermitLaunchUrl();
}

base::TimeTicks WebUIToolbarWebView::GetNavigationStartTicks() const {
  auto* ui = GetWebUIToolbarUI();
  return ui ? ui->navigation_start_ticks() : base::TimeTicks();
}

void WebUIToolbarWebView::OnHomeButtonDropUrl() {
  // Use the drag's URL as captured before `RenderWidgetHost::FilterDropData`,
  // which is the one the native home button sees.
  if (std::optional<GURL> url =
          webui_toolbar::WebUIToolbarDragState::TakeDragUrl(GetWebContents())) {
    home_control_.OnHomeButtonDropUrl(*url);
  }
}

void WebUIToolbarWebView::OnHomeButtonDropFile(
    const gfx::PointF& drop_position) {
  if (std::optional<GURL> url = web_view_->ConsumeDroppedUrl(drop_position)) {
    home_control_.OnHomeButtonDropUrl(*url);
  }
}

void WebUIToolbarWebView::OnHomeButtonDropText(const std::string& text) {
  if (!home_control_.ShouldHandleDropText()) {
    return;
  }
  drop_navigator_->NavigateToDroppedText(text);
}

void WebUIToolbarWebView::OnToolbarDropUrl() {
  // See `OnHomeButtonDropUrl()`.
  if (std::optional<GURL> url =
          webui_toolbar::WebUIToolbarDragState::TakeDragUrl(GetWebContents())) {
    drop_navigator_->NavigateToDroppedUrl(*url);
  }
}

void WebUIToolbarWebView::OnToolbarDropText(const std::string& text) {
  drop_navigator_->NavigateToDroppedText(text);
}

void WebUIToolbarWebView::OnToolbarDropFile(const gfx::PointF& drop_position) {
  if (std::optional<GURL> url = web_view_->ConsumeDroppedUrl(drop_position)) {
    browser_->OpenGURL(*url, ui::mojom::WindowOpenDisposition::kCurrentTab);
  }
}

void WebUIToolbarWebView::OnReloadControlStateChanged(
    toolbar_ui_api::mojom::ReloadControlStatePtr state) {
  if (*state != *last_queued_state_.reload_control_state) {
    last_queued_state_.reload_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnSplitTabsControlStateChanged(
    toolbar_ui_api::mojom::SplitTabsControlStatePtr state) {
  if (*state != *last_queued_state_.split_tabs_control_state) {
    last_queued_state_.split_tabs_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnBackForwardStateChanged() {
  auto state = GetBackForwardState();
  if (*state != *last_queued_state_.back_forward_control_state) {
    last_queued_state_.back_forward_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnHomeControlStateChanged(
    toolbar_ui_api::mojom::HomeControlStatePtr state) {
  if (*state != *last_queued_state_.home_control_state) {
    last_queued_state_.home_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnPerformanceInterventionControlStateChanged(
    toolbar_ui_api::mojom::PerformanceInterventionControlStatePtr state) {
  if (*state != *last_queued_state_.performance_intervention_control_state) {
    last_queued_state_.performance_intervention_control_state =
        std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnAppMenuControlStateChanged(
    toolbar_ui_api::mojom::AppMenuControlStatePtr state) {
  if (*state != *last_queued_state_.app_menu_control_state) {
    last_queued_state_.app_menu_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnOverflowButtonControlStateChanged(
    toolbar_ui_api::mojom::OverflowButtonControlStatePtr state) {
  if (*state != *last_queued_state_.overflow_button_control_state) {
    last_queued_state_.overflow_button_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnBatterySaverControlStateChanged(
    toolbar_ui_api::mojom::BatterySaverControlStatePtr state) {
  if (*state != *last_queued_state_.battery_saver_control_state) {
    last_queued_state_.battery_saver_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnOmniboxViewStateChanged(
    toolbar_ui_api::mojom::OmniboxViewStatePtr state) {
  if (*state != *last_queued_state_.location_bar_state->omnibox_view_state) {
    last_queued_state_.location_bar_state->omnibox_view_state =
        std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnLocationBarFlagsChanged(
    toolbar_ui_api::mojom::LocationBarFlagsPtr state) {
  if (*state != *last_queued_state_.location_bar_state->location_bar_flags) {
    last_queued_state_.location_bar_state->location_bar_flags =
        std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnSelectedKeywordChanged(
    toolbar_ui_api::mojom::SelectedKeywordStatePtr state) {
  // mojo::Equals helps deal with nullability here.
  if (!mojo::Equals(state,
                    last_queued_state_.location_bar_state->selected_keyword)) {
    last_queued_state_.location_bar_state->selected_keyword = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnLhsChipsStateChanged(
    toolbar_ui_api::mojom::LhsChipsStatePtr state) {
  if (!mojo::Equals(state,
                    last_queued_state_.location_bar_state->lhs_chips_state)) {
    last_queued_state_.location_bar_state->lhs_chips_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnLocationBarFocusWithinChanged(
    toolbar_ui_api::mojom::LocationBarFocusWithin focus_within) {
  if (location_bar_) {
    location_bar_->SetDomFocusWithin(focus_within);
  }
}

void WebUIToolbarWebView::OnLhsChipMousePressed(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    bool is_middle_click) {
  if (location_bar_) {
    location_bar_->OnLhsChipMousePressed(identifier, is_middle_click);
  }
}

void WebUIToolbarWebView::OnLhsChipClicked(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    bool is_mouse_interaction,
    uint32_t state_token) {
  if (location_bar_) {
    location_bar_->OnLhsChipClicked(identifier, is_mouse_interaction,
                                    state_token);
  }
}

void WebUIToolbarWebView::OnLhsChipPointerEntered(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (location_bar_) {
    location_bar_->OnLhsChipPointerEntered(identifier);
  }
}

void WebUIToolbarWebView::OnLhsChipPointerExited(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (location_bar_) {
    location_bar_->OnLhsChipPointerExited(identifier);
  }
}

void WebUIToolbarWebView::OnLhsChipExpandAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (location_bar_) {
    location_bar_->OnLhsChipExpandAnimationEnded(identifier);
  }
}

void WebUIToolbarWebView::OnLhsChipCollapseAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (location_bar_) {
    location_bar_->OnLhsChipCollapseAnimationEnded(identifier);
  }
}

void WebUIToolbarWebView::OnLhsChipDrag(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    ui::mojom::DragEventSource source) {
  if (location_bar_) {
    location_bar_->OnLhsChipDrag(identifier, source);
  }
}

void WebUIToolbarWebView::OnPinnedToolbarActionsStateChanged(
    std::vector<toolbar_ui_api::mojom::PinnedToolbarActionStatePtr> state) {
  if (!mojo::Equals(state, last_queued_state_.pinned_toolbar_actions_state)) {
    last_queued_state_.pinned_toolbar_actions_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnExtensionsStateChanged(
    std::vector<extensions_bar::mojom::ExtensionActionInfoPtr> state) {
  if (!mojo::Equals(state, last_queued_state_.extensions_state)) {
    last_queued_state_.extensions_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnContentSettingChanged(
    std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr> state) {
  if (!mojo::Equals(state, last_queued_state_.location_bar_state
                               ->content_setting_image_states)) {
    last_queued_state_.location_bar_state->content_setting_image_states =
        std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnPageActionChanged(
    std::vector<toolbar_ui_api::mojom::PageActionStatePtr> state) {
  if (!mojo::Equals(
          state, last_queued_state_.location_bar_state->page_action_states)) {
    last_queued_state_.location_bar_state->page_action_states =
        std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnAvatarControlStateChanged(
    toolbar_ui_api::mojom::AvatarControlStatePtr state) {
  if (!mojo::Equals(state, last_queued_state_.avatar_control_state)) {
    last_queued_state_.avatar_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnMediaControlStateChanged(
    toolbar_ui_api::mojom::MediaControlStatePtr state) {
  if (!mojo::Equals(state, last_queued_state_.media_control_state)) {
    last_queued_state_.media_control_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnGlicButtonStateChanged(
    toolbar_ui_api::mojom::GlicButtonStatePtr state) {
  if (!mojo::Equals(state, last_queued_state_.glic_button_state)) {
    last_queued_state_.glic_button_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnGlicActorTaskIconStateChanged(
    toolbar_ui_api::mojom::GlicActorTaskIconStatePtr state) {
  if (!mojo::Equals(state, last_queued_state_.glic_actor_task_icon_state)) {
    last_queued_state_.glic_actor_task_icon_state = std::move(state);
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnFocusRequested(
    toolbar_ui_api::mojom::FocusRequestTarget target) {
  RequestFocusForTarget(/*pane=*/nullptr, target);
}

void WebUIToolbarWebView::OnPaneFocusRequested(
    views::AccessiblePaneView* pane,
    toolbar_ui_api::mojom::FocusRequestTarget target) {
  RequestFocusForTarget(pane, target);
}

void WebUIToolbarWebView::RequestFocusForTarget(
    views::AccessiblePaneView* pane,
    toolbar_ui_api::mojom::FocusRequestTarget target) {
  // Record the request before focusing the WebView: if focus is granted
  // synchronously it re-enters `OnInternalWebViewFocused()`, which observes
  // `pending_focus_request_` (skipping `OnToolbarFocused()` and
  // non-location-bar focus restoration), while `in_focus_request_` defers
  // flushing until after `pane->SetPaneFocus()` finishes updating
  // `keyboard_navigable`.
  pending_focus_request_ = target;
  {
    base::AutoReset<bool> in_focus_request(&in_focus_request_, true);
    // Focus the WebView as well, besides the JS focus.
    if (pane) {
      pane->SetPaneFocus(web_view_);
    } else {
      web_view_->RequestFocus();
    }
  }
  // Flushes once `SetPaneFocus()` / `RequestFocus()` has updated both
  // `web_view_` focus and `pane_has_focus_` / `keyboard_navigable` (also
  // covering the case where `web_view_` already held focus). Otherwise the
  // request stays pending until the page initializes, `web_view_` focuses, and
  // any pending `PushToolbarState()` runs.
  MaybeFlushPendingFocusRequest();
}

void WebUIToolbarWebView::FocusOut(bool reverse) {
  auto* focus_manager = GetFocusManager();
  if (!focus_manager || focus_manager->GetFocusedView() != web_view_) {
    return;
  }
  focus_manager->AdvanceFocus(reverse);
}

void WebUIToolbarWebView::OnKeyboardNavigableMaybeChanged() {
  bool should_be_key_navigable = false;
#if BUILDFLAG(IS_MAC)
  if (auto* focus_manager = GetFocusManager()) {
    should_be_key_navigable = focus_manager->keyboard_accessible();
  }
#else
  if (pane_) {
    should_be_key_navigable = pane_->pane_has_focus();
  }
#endif
  if (last_queued_state_.keyboard_navigable != should_be_key_navigable) {
    last_queued_state_.keyboard_navigable = should_be_key_navigable;
    PostPushToolbarState();
  }
}

void WebUIToolbarWebView::OnPaneHasFocusChanged(bool) {
  OnKeyboardNavigableMaybeChanged();
}

void WebUIToolbarWebView::OnInternalWebViewFocused() {
  const std::optional<toolbar_ui_api::mojom::FocusRequestTarget>
      pending_target = pending_focus_request_;
  const bool had_pending_focus_request = pending_target.has_value();
  // Defer flushing while inside `RequestFocusForTarget()` so `SetPaneFocus()`
  // can update `pane_has_focus_` / `keyboard_navigable` and queue any state
  // push before `OnFocusRequested()` is sent.
  if (!in_focus_request_) {
    MaybeFlushPendingFocusRequest();
  }
  // Only notify `location_bar_` when `web_view_` gains focus outside of an
  // explicit `OnFocusRequested()` flow or pre-menu widget activation (e.g. when
  // `FocusManager` restores focus to `web_view_` on browser widget activation).
  if (!had_pending_focus_request && !in_focus_request_ &&
      !activating_for_menu_ && location_bar_) {
    location_bar_->OnToolbarFocused();
  }
  // Restore effective focus-within now that `web_view_` holds Views focus,
  // unless activating for a menu or explicitly directing focus to a
  // non-location-bar toolbar target.
  if (location_bar_ && !activating_for_menu_ &&
      (!pending_target ||
       ShouldRestoreLocationBarFocusForTarget(*pending_target))) {
    location_bar_->RestoreFocusWithinIfDomFocused();
  }
}

bool WebUIToolbarWebView::IsPendingFocusRequestReady() const {
  return pending_focus_request_.has_value() &&
         initialization_state_ == InitializationState::kInitialized &&
         web_view_->HasFocus();
}

void WebUIToolbarWebView::MaybeFlushPendingFocusRequest() {
  // Only notify the WebUI once `web_view_` actually holds views focus. On an
  // inactive widget, `RequestFocus()` only stores the view until activation
  // rather than focusing it immediately. Notifying the WebUI early would mark
  // the omnibox edit model focused, and if another focus request later replaces
  // the stored view, no `Blur()` would arrive to clear it. Wait for
  // `OnInternalWebViewFocused()` instead, matching `OmniboxViewViews`.
  if (IsPendingFocusRequestReady()) {
    if (state_push_weak_ptr_factory_.HasWeakPtrs()) {
      // Wait for the posted `PushToolbarState()` before adjusting focus, since
      // pending state may affect which elements are focusable (such as
      // `keyboard_navigable`), while avoiding a synchronous flush of a
      // partially updated `ToolbarState` mid-task. `PushToolbarState()` calls
      // back here once the state is sent.
      return;
    }
    const toolbar_ui_api::mojom::FocusRequestTarget target =
        *std::exchange(pending_focus_request_, std::nullopt);
    if (WebUIToolbarUI* web_ui = GetWebUIToolbarUI()) {
      web_ui->OnFocusRequested(target);
    }
    return;
  }

  if (!pending_focus_request_ ||
      initialization_state_ != InitializationState::kInitialized) {
    // Nothing to do, or the page can't take the request yet. Keep it pending:
    // focus may still be in flux while the page initializes (widget activation
    // clears and restores focus; on Mac, native first responder changes such
    // as `WebView::SetUpNewMainFrame()` re-focusing the native view when the
    // WebUI page's frame is swapped in can briefly clear views focus too), so
    // don't try to judge the request before the page is ready.
    return;
  }

  // The page is ready but the WebView doesn't hold views focus. Keep waiting
  // only if focus is set to come back to the WebView on its own, i.e. it is
  // the FocusManager's stored focus view: that's the case when the widget is
  // inactive and focus is restored on activation, or when focus was merely
  // cleared (`FocusManager::ClearFocus()` keeps the stored view). Otherwise
  // focus has moved to some other view since the request was made (or the
  // request never got focus to begin with, e.g. because the WebView wasn't
  // focusable), so the request is stale: drop it rather than letting it fire
  // on some unrelated later focus of the WebView. This mirrors
  // `LocationBarView::FocusLocation()`, which gives up when `RequestFocus()`
  // on the omnibox doesn't take.
  views::FocusManager* focus_manager = GetFocusManager();
  if (!focus_manager || focus_manager->GetStoredFocusView() != web_view_) {
    pending_focus_request_.reset();
  }
}

void WebUIToolbarWebView::HandleOmniboxContextMenu(
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type,
    content::ContextMenuParams params) {
  EnsureWidgetActive();
  if (location_bar_) {
    location_bar_->HandleContextMenu(GetWidget(), point, source_type, params);
  }
}

void WebUIToolbarWebView::EnsureWidgetActive() {
  // Opening a toolbar menu via a WebUI click occurs asynchronously after an IPC
  // round-trip. If the Omnibox popup widget reclaimed activation in the
  // meantime, ensure the browser widget is active before running the menu so
  // subsequent focus changes within the browser widget (e.g. opening the Find
  // bar from the menu) do not trigger a widget activation change that cancels
  // the menu prematurely. Check `ShouldPaintAsActive()` so an inactive browser
  // window in the background is not pulled to the front.
  views::Widget* widget = GetWidget();
  if (widget && !widget->IsActive() && widget->ShouldPaintAsActive()) {
    // Suppress `location_bar_->OnToolbarFocused()` if `Activate()`
    // synchronously restores focus to `web_view_`, so the omnibox popup does
    // not reclaim activation before the menu opens.
    base::AutoReset<bool> activating_for_menu(&activating_for_menu_, true);
    widget->Activate();
  }
}

bool WebUIToolbarWebView::IsPositionInWindowCaption(
    const gfx::Point& point) const {
  if (!draggable_region_ || !web_view_ || !web_view_->GetVisible()) {
    return false;
  }
  // The draggable region is reported by the renderer in DIPs relative to the
  // WebView's origin.
  const gfx::Point point_in_web_view =
      views::View::ConvertPointToTarget(this, web_view_, point);
  return draggable_region_->contains(point_in_web_view.x(),
                                     point_in_web_view.y());
}

void WebUIToolbarWebView::SetDraggableRegion(SkRegion draggable_region) {
  draggable_region_ = std::move(draggable_region);
}

void WebUIToolbarWebView::SetDraggableRegionsEnabled(bool enabled) {
  if (!enabled) {
    draggable_region_.reset();
  }
  if (web_contents()) {
    web_contents()->SetSupportsDraggableRegions(enabled);
  }
}

std::optional<GURL> WebUIToolbarWebView::ConsumeDroppedUrl(
    const gfx::PointF& drop_position) {
  return web_view_->ConsumeDroppedUrl(drop_position);
}

void WebUIToolbarWebView::OnTouchUiChanged() {
  ++last_queued_state_.layout_constants_version;
  last_queued_state_.touch_ui = ui::TouchUiController::Get()->touch_ui();
  PostPushToolbarState();
}

void WebUIToolbarWebView::PostPushToolbarState() {
  // The toolbar is implemented by many individual elements that all update
  // their state separately. To avoid significant visual flicker caused by
  // repeated state pushes that only update individual elements, we delay
  // the actual push until later by posting it here in the hopes that other
  // controls will complete their state changes before we do the actual push.
  // This way the eventual push updates all controls synchronously without
  // inter-element flicker.

  // However, a steady stream of state updates must not be able to defer the
  // push indefinitely. If a push is already pending and has been deferred for
  // at least `kMaxStatePushDelay`, stop deferring it: leave the already-posted
  // push in place rather than cancelling and re-posting it. It will push the
  // latest state when it runs. The push still happens via PostTask(), rather
  // than synchronously, because callers may rely on state pushes always
  // happening via PostTask() to prevent sending inconsistent intermediate
  // states.
  static constexpr base::TimeDelta kMaxStatePushDelay = base::Milliseconds(100);
  const base::TimeTicks now = clock_->NowTicks();
  if (state_push_weak_ptr_factory_.HasWeakPtrs()) {
    // Also stop re-deferring once a focus request is ready and only waiting on
    // this push, so repeated state updates do not delay focus up to
    // `kMaxStatePushDelay`. The already-posted push still waits for the current
    // task to finish.
    if (IsPendingFocusRequestReady() ||
        now - pending_state_push_start_time_ >= kMaxStatePushDelay) {
      return;
    }
  } else {
    pending_state_push_start_time_ = now;
  }

  // We want to delay the actual monolithic state push until all controls
  // have had a chance to update their state. We do this by cancelling any
  // pending state pushes here.
  state_push_weak_ptr_factory_.InvalidateWeakPtrs();

  // Then waiting to perform the push of the latest state until the last posted
  // invocation of PushToolbarState from here. Note that this post may also
  // get cancelled if later updates trickle in.  If the state gets modified
  // after this post, there is a fair chance that there may still be other
  // pending tasks to further update the state, so we keep cancelling pending
  // posts and issuing a later post of PushToolbarState().
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&WebUIToolbarWebView::PushToolbarState,
                                state_push_weak_ptr_factory_.GetWeakPtr()));
}

void WebUIToolbarWebView::PushToolbarState() {
  // Cancel any posted push and clear the `WeakPtr` still held by a running
  // `OnceCallback` before calling `MaybeFlushPendingFocusRequest()`.
  state_push_weak_ptr_factory_.InvalidateWeakPtrs();
  if (WebUIToolbarUI* web_ui = GetWebUIToolbarUI()) {
    web_ui->OnToolbarStateChanged(last_queued_state_);
  }
  MaybeFlushPendingFocusRequest();
}

void WebUIToolbarWebView::FlushPendingToolbarState() {
  if (!state_push_weak_ptr_factory_.HasWeakPtrs()) {
    return;  // No push is pending.
  }
  // `PushToolbarState()` invalidates pending weak pointers to cancel the posted
  // task and sends the state now.
  PushToolbarState();
}

toolbar_ui_api::mojom::BackForwardControlStatePtr
WebUIToolbarWebView::GetBackForwardState() const {
  auto state = toolbar_ui_api::mojom::BackForwardControlState::New();
  state->back_button_state = back_control_.GetButtonState();
  state->forward_button_state = forward_control_.GetButtonState();
  state->window_is_maximized_or_fullscreen = window_is_maximized_or_fullscreen_;
  return state;
}

gfx::Size WebUIToolbarWebView::ComputeLayout(
    views::SizeBound available_width,
    ButtonOverflowInfo* button_overflow_info,
    bool force_location_bar) const {
  // When the WebUI toolbar is fully enabled, overflow is handled entirely in
  // Javascript, so when computing a layout for a bounded width, exclude all
  // elements that Javascript may overflow (split tabs button, avatar button,
  // forward button, home button, pinned toolbar actions, and extension actions
  // other than the extensions menu button), since they may be hidden to fit in
  // the available space, and include the overflow button, which Javascript
  // shows when elements are hidden. When unbounded, include everything other
  // than the overflow button, so the preferred size has room for all elements.
  const bool exclude_overflowable_elements =
      is_webui_toolbar_fully_enabled_ && available_width.is_bounded();
  const bool allow_overflow = !ToolbarControllerUtil::PreventOverflow();

  // Add everything that cannot overflow.

  const int button_size =
      GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  int button_count = 0;
  int avatar_extra_width = 0;
  // Back button
  button_count += features::IsWebUIBackForwardButtonEnabled();
  button_count += features::IsWebUIReloadButtonEnabled();
  if (!exclude_overflowable_elements) {
    if (!allow_overflow) {
      button_count += features::IsWebUIBackForwardButtonEnabled() &&
                      forward_control_.IsPinned();
      button_count +=
          features::IsWebUIHomeButtonEnabled() && home_control_.IsPinned();
    }
    button_count += features::IsWebUISplitTabsButtonEnabled() &&
                    split_tabs_control_.IsVisible();
    if (const int avatar_width = avatar_control_.GetWidth(); avatar_width > 0) {
      ++button_count;
      avatar_extra_width = std::max(0, avatar_width - button_size);
    }
    button_count += features::IsWebUIBatterySaverButtonEnabled() &&
                    battery_saver_control_.IsVisible();
    button_count += features::IsWebUIPerformanceInterventionButtonEnabled() &&
                    performance_intervention_control_.IsButtonShowing();
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    button_count +=
        features::IsWebUIMediaButtonEnabled() && media_control_.IsVisible();
#endif
  }
  // Overflow button
  button_count += exclude_overflowable_elements;
  if (features::IsWebUIGlicButtonEnabled() && glic_control_.IsVisible()) {
    button_count += 1 + glic_actor_task_icon_control_.ShouldShow();
  }
  button_count += features::IsWebUIAppMenuButtonEnabled();

  const int gap = GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  const gfx::Insets default_insets =
      ::GetLayoutInsets(LayoutInset::TOOLBAR_INTERIOR_MARGIN);
  // The WebUI toolbar spans the toolbar's full height, including the vertical
  // interior margins, which ToolbarView lets it overlap through
  // views::kInternalPaddingKey. CSS vertically centers the controls. This
  // leaves room for things drawn just outside a control, like outset focus
  // rings, which the viewport would clip if the WebUI toolbar were only as tall
  // as the controls.
  const int height = button_size + default_insets.height();
  int width = button_count * button_size;
  if (button_count > 0) {
    width += (button_count - 1) * gap;
  }
  width += avatar_extra_width;
  if (features::IsWebUIGlicButtonEnabled() && glic_control_.IsVisible()) {
    // The split Glic half is at least as wide as Views' collapsed GlicButton
    // (kCollapsedWidth = 41px, clamped to at least button_size + 2px of
    // unpainted kSpaceBetweenButtons padding in
    // ToolbarGlicButton::CalculatePreferredSize()), and the actor task icon
    // follows it with no gap. Kept in sync with glic_button.css.
    if (glic_control_.GetIsSplit()) {
      const int split_glic_width = std::max(
          glic::kCollapsedWidth, button_size + glic::kSpaceBetweenButtons);
      width += split_glic_width - (button_size + gap);
    }
    // The actor task icon is never narrower than the button height plus the
    // nudge label margin, matching ToolbarGlicActorTaskIcon::GetMinimumSize().
    // Kept in sync with glic_actor_task_icon.css.
    if (glic_actor_task_icon_control_.ShouldShow()) {
      width += glic::kActorNudgeLabelMargin;
    }
  }

  // TODO(crbug.com/517948314): This isn't sizing the forward button correctly.
  if (features::IsWebUIBackForwardButtonEnabled()) {
    width += GetMirrored() ? default_insets.right() : default_insets.left();
  }

  if (features::IsWebUIAppMenuButtonEnabled()) {
    width += GetMirrored() ? default_insets.left() : default_insets.right();
  }

  // Handle overflowable / resizable controls here, with highest priority
  // controls handled first. Unlike the views code, this code does not currently
  // allow the split tab button to overflow, due to issues with relative
  // priorities.
  //
  // TODO(crbug.com/517885636): Allow the split tab button to be hidden.

  if (location_bar_) {
    // Initial location bar computation. This computes the size of the location
    // bar, only taking into account space allocated to it that's "higher
    // priority" than the overflowable buttons. After this block, the state of
    // the overflowable buttons is computed, and then any remaining space is
    // added to the location bar.
    //
    // This always sets `location_bar_width` to be a value between its min and
    // preferred widths.

    // Matches the margins in location_bar.css. The location bar has margins of
    // `kLocationBarMargin - kToolbarIconDefaultMargin` on both sides, in
    // addition to the `kToolbarIconDefaultMargin` gap between it and its
    // neighbors. One of those gaps is already accounted for by the button gaps
    // above.
    width += 2 * GetLayoutConstant(LayoutConstant::kLocationBarMargin) - gap;

    int location_bar_width = 0;
    if (!available_width.is_bounded() || force_location_bar) {
      // If getting preferred size, or forcing the location bar to use at least
      // its preferred size, use its preferred size.
      location_bar_width = location_bar_->PreferredSize().width();
    } else {
      // Use preferred width if there's enough space available for that.
      int preferred_width = location_bar_->PreferredSize().width();
      if (preferred_width + width < available_width.value()) {
        location_bar_width = preferred_width;
      } else {
        // Otherwise, use max of min location bar width and available width,
        // excluding width already taken up by elements that can't be hidden.
        location_bar_width = std::max(location_bar_->MinimumSize().width(),
                                      available_width.value() - width);
      }
    }
    width += location_bar_width;
    if (button_overflow_info) {
      button_overflow_info->location_bar_width = location_bar_width;
    }
  }

  if (!exclude_overflowable_elements) {
    // Figure out if the forward and home buttons should be overflowed, and
    // update width if they're visible. When `!allow_overflow`, they were
    // already counted above before sizing the location bar.
    if (allow_overflow) {
      if (features::IsWebUIBackForwardButtonEnabled() &&
          forward_control_.IsPinned()) {
        int next_button_width = NextButtonWidth(button_size, gap, button_count);
        bool is_forward_button_overflowed =
            available_width.is_bounded() &&
            next_button_width + width > available_width.value();
        if (!is_forward_button_overflowed) {
          ++button_count;
          width += next_button_width;
        }
        if (button_overflow_info) {
          button_overflow_info->is_forward_button_overflowed =
              is_forward_button_overflowed;
        }
      }

      if (features::IsWebUIHomeButtonEnabled() && home_control_.IsPinned()) {
        int next_button_width = NextButtonWidth(button_size, gap, button_count);
        bool is_home_button_overflowed =
            available_width.is_bounded() &&
            next_button_width + width > available_width.value();
        if (!is_home_button_overflowed) {
          ++button_count;
          width += next_button_width;
        }
        if (button_overflow_info) {
          button_overflow_info->is_home_button_overflowed =
              is_home_button_overflowed;
        }
      }
    }

    if (features::IsWebUIPinnedToolbarActionsEnabled()) {
      if (int pinned_width = pinned_toolbar_actions_.GetWidth()) {
        width += !!width * gap;  // Add gap if prior controls.
        width += pinned_width;
      }
    }
  } else if (features::IsWebUIPinnedToolbarActionsEnabled() &&
             pinned_toolbar_actions_.GetWidth()) {
    // When Javascript hides all pinned toolbar actions due to overflow, the
    // pinned toolbar actions container itself is still displayed, with a width
    // of 0, so there's still a gap between it and the previous control.
    //
    // TODO(crbug.com/580772604): Pinned toolbar actions that are popped out are
    // never hidden by Javascript, so should be included here.
    width += gap;
  }

  if (features::IsWebUIExtensionsContainerEnabled()) {
    // Only use the minimum width when Javascript handles overflow. Otherwise,
    // extension actions are never hidden.
    if (int extensions_width = extensions_container_.GetWidth(
            exclude_overflowable_elements
                ? WebUIToolbarExtensionsContainerWrapper::WidthType::kMinWidth
                : WebUIToolbarExtensionsContainerWrapper::WidthType::
                      kPreferredWidth)) {
      width += !!width * gap;  // Add gap if prior controls.
      width += extensions_width;
    }
  }

  // If there are bounds, there's more space available than `width`, and we're
  // displaying the location bar, add all remaining available width to the
  // location bar.
  if (available_width.is_bounded() && width <= available_width.value() &&
      location_bar_) {
    if (button_overflow_info) {
      button_overflow_info->location_bar_width +=
          available_width.value() - width;
    }
    return gfx::Size(available_width.value(), height);
  }

  // Otherwise, return the width of all buttons that we want to display.
  return gfx::Size(width, height);
}

void WebUIToolbarWebView::UpdateButtonOverflowState() {
  // If all controls are being managed by WebUI, overflow is handled entirely in
  // Javascript instead of C++.
  if (is_webui_toolbar_fully_enabled_) {
    return;
  }

  // Compute layout to determine which buttons to hide. Ignore the returned
  // Size.
  ButtonOverflowInfo button_overflow_info;
  ComputeLayout(bounds().width(), &button_overflow_info);

  // Safe to call this even if the buttons are not being handled by the WebUI,
  // and this needs to be called even if they aren't pinned, so they correctly
  // track that they have not overflowed.
  forward_control_.SetIsOverflowed(
      button_overflow_info.is_forward_button_overflowed);
  home_control_.SetIsOverflowed(button_overflow_info.is_home_button_overflowed);
}

gfx::Size WebUIToolbarWebView::FlexLayoutRule(bool force_location_bar,
                                              const views::View*,
                                              const views::SizeBounds& bounds) {
  return ComputeLayout(bounds.width(), /*button_overflow_info=*/nullptr,
                       force_location_bar);
}

bool WebUIToolbarWebView::RuleEnabledPredicate(
    int current_flex_order,
    const views::SizeBounds& bounds) {
  // This object may not be a top-level view, or a child of a view without a
  // LayoutManager.
  CHECK(parent() && parent()->GetLayoutManager());

  // If unbounded, order doesn't matter, as everything will get all the space
  // they need. Use lowest order / highest priority rule in that case.
  if (!bounds.width().is_bounded()) {
    return true;
  }

  auto* flex_layout =
      static_cast<views::FlexLayout*>(parent()->GetLayoutManager());

  int test_width = flex_layout->CalculateMainAxisSpaceAvailableToView(
      this, current_flex_order, bounds);

  ButtonOverflowInfo button_overflow_info;
  ComputeLayout(views::SizeBound(test_width), &button_overflow_info);

  // Return true to use the location bar's higher priority for the entire WebUI
  // toolbar if the location bar can't get its preferred size at the higher
  // priority. Otherwise, return false to use the navigation buttons' lower
  // priority for the WebUI toolbar and set the min size to include the
  // location bar occupying its preferred size.
  return button_overflow_info.location_bar_width <
         location_bar_->PreferredSize().width();
}

gfx::Rect WebUIToolbarWebView::ConvertBoundsFromCssPixelsToScreenCoords(
    const gfx::RectF& bounds_in_css_pixels) const {
  CHECK(web_view_);
  // The coordinates are in CSS pixels relative the viewport origin. We need
  // to multiply by the page scaling factor to convert them to DIPs before we
  // can use them as the bounding rectangle relative to the viewport origin to
  // show the menu.
  double page_zoom_scale = blink::ZoomLevelToZoomFactor(
      zoom::ZoomController::GetZoomLevelForWebContents(
          web_view_->web_contents()));
  gfx::Rect screen_rect = gfx::ToEnclosingRect(
      gfx::ScaleRect(bounds_in_css_pixels, page_zoom_scale));

  // Add the offset of the WebView's top-left corner in screen coordinates to
  // convert the relative rect to an absolute screen rect.
  screen_rect.Offset(GetBoundsInScreen().origin().OffsetFromOrigin());
  return screen_rect;
}

BEGIN_METADATA(WebUIToolbarWebView)
END_METADATA
