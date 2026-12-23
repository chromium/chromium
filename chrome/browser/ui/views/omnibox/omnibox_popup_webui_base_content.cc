// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"

#include <string_view>

#include "base/auto_reset.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/omnibox/full_webui_omnibox_frame.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_tab_selection_listener.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/grit/generated_resources.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/widget/widget.h"

namespace {

// Searches past the location bar view in its widget so
// `FocusManager::AdvanceFocus()` leaves the Full WebUI omnibox cleanly in both
// hosting modes: skipping covered children inside `LocationBarView` when
// hosted there, and leaving the separate popup widget when hosted in one.
class OmniboxPopupFocusTraversable : public views::FocusTraversable,
                                     public views::FocusSearch {
 public:
  explicit OmniboxPopupFocusTraversable(
      OmniboxPopupPresenterDelegate* presenter_delegate)
      : views::FocusSearch(/*root=*/nullptr,
                           /*cycle=*/false,
                           /*accessibility_mode=*/false),
        presenter_delegate_(CHECK_DEREF(presenter_delegate)) {}
  OmniboxPopupFocusTraversable(const OmniboxPopupFocusTraversable&) = delete;
  OmniboxPopupFocusTraversable& operator=(const OmniboxPopupFocusTraversable&) =
      delete;
  ~OmniboxPopupFocusTraversable() override = default;

  // views::FocusTraversable:
  views::FocusSearch* GetFocusSearch() override { return this; }
  views::FocusTraversable* GetFocusTraversableParent() override {
    return nullptr;
  }
  views::View* GetFocusTraversableParentView() override {
    // Wrap around in the top-level browser widget rather than a child overlay
    // widget (e.g. `OverlayWidgetMac` in macOS fullscreen), whose
    // `focus_traverses_out()` would otherwise loop back into a separate popup
    // widget's own `FocusManager`.
    views::Widget* location_bar_widget =
        presenter_delegate_->GetLocationBarWidget();
    views::Widget* top_level_widget =
        location_bar_widget ? location_bar_widget->GetTopLevelWidget()
                            : nullptr;
    return top_level_widget ? top_level_widget->GetRootView() : nullptr;
  }

  // views::FocusSearch:
  views::View* FindNextFocusableView(
      views::View* starting_view,
      SearchDirection search_direction,
      TraversalDirection traversal_direction,
      StartingViewPolicy check_starting_view,
      AnchoredDialogPolicy can_go_into_anchored_dialog,
      views::FocusTraversable** focus_traversable,
      views::View** focus_traversable_view) override {
    *focus_traversable = nullptr;
    *focus_traversable_view = nullptr;

    views::Widget* location_bar_widget =
        presenter_delegate_->GetLocationBarWidget();
    views::View* location_bar_view =
        presenter_delegate_->GetLocationBarFocusRestoreView();
    if (!location_bar_widget || !location_bar_widget->GetFocusTraversable() ||
        !location_bar_view) {
      return nullptr;
    }

    views::FocusTraversable* location_bar_traversable =
        location_bar_widget->GetFocusTraversable();
    views::View* next_view =
        location_bar_traversable->GetFocusSearch()->FindNextFocusableView(
            location_bar_view, search_direction, TraversalDirection::kUp,
            StartingViewPolicy::kSkipStartingView,
            AnchoredDialogPolicy::kCanGoIntoAnchoredDialog, focus_traversable,
            focus_traversable_view);
    if (next_view || *focus_traversable) {
      return next_view;
    }

    // Chain through `location_bar_widget`'s parent traversable (e.g.
    // `ImmersiveModeControllerMac` in macOS fullscreen) using its own parent
    // view (`overlay_view_`). `FocusTraversable` exposes only one parent view,
    // which `GetFocusTraversableParentView()` above uses for top-level
    // wrap-around instead of the overlay widget.
    views::FocusTraversable* parent_traversable =
        location_bar_traversable->GetFocusTraversableParent();
    views::View* parent_view =
        location_bar_traversable->GetFocusTraversableParentView();
    if (parent_traversable && parent_traversable->GetFocusSearch() &&
        parent_view) {
      return parent_traversable->GetFocusSearch()->FindNextFocusableView(
          parent_view, search_direction, TraversalDirection::kUp,
          StartingViewPolicy::kSkipStartingView,
          AnchoredDialogPolicy::kSkipAnchoredDialog, focus_traversable,
          focus_traversable_view);
    }
    return nullptr;
  }

 private:
  const raw_ref<OmniboxPopupPresenterDelegate> presenter_delegate_;
};

}  // namespace

OmniboxPopupWebUIBaseContent::OmniboxPopupWebUIBaseContent(
    OmniboxPopupContentDelegate* content_delegate,
    LocationBar* location_bar,
    OmniboxController* controller,
    bool top_rounded_corners)
    : OmniboxPopupWebUIBaseContent(content_delegate,
                                   /*sizer=*/nullptr,
                                   /*config=*/{},
                                   location_bar,
                                   controller,
                                   top_rounded_corners,
                                   /*contents=*/nullptr) {}

OmniboxPopupWebUIBaseContent::OmniboxPopupWebUIBaseContent(
    OmniboxPopupContentDelegate* content_delegate,
    OmniboxPopupContentSizer* sizer,
    OmniboxPopupContentConfig config,
    LocationBar* location_bar,
    OmniboxController* controller,
    bool top_rounded_corners)
    : OmniboxPopupWebUIBaseContent(content_delegate,
                                   sizer,
                                   config,
                                   location_bar,
                                   controller,
                                   top_rounded_corners,
                                   /*contents=*/nullptr) {}

OmniboxPopupWebUIBaseContent::OmniboxPopupWebUIBaseContent(
    OmniboxPopupContentDelegate* content_delegate,
    OmniboxPopupContentSizer* sizer,
    OmniboxPopupContentConfig config,
    LocationBar* location_bar,
    OmniboxController* controller,
    bool top_rounded_corners,
    std::unique_ptr<ContentsWrapper> contents)
    : views::WebView(location_bar->GetProfile()),
      content_delegate_(content_delegate),
      sizer_(sizer),
      config_(config),
      location_bar_(location_bar),
      presenter_delegate_(location_bar ? location_bar->GetPresenterDelegate()
                                       : nullptr),
      controller_(controller),
      top_rounded_corners_(top_rounded_corners),
      contents_wrapper_(std::move(contents)),
      last_location_bar_width_(location_bar->BoundsInScreen().width()) {
  location_bar_->AddLocationBarObserver(this);
}

OmniboxPopupWebUIBaseContent::~OmniboxPopupWebUIBaseContent() {
  location_bar_->RemoveLocationBarObserver(this);
}

std::unique_ptr<OmniboxPopupWebUIBaseContent::ContentsWrapper>
OmniboxPopupWebUIBaseContent::ReleaseContentsWrapper() {
  CHECK(contents_wrapper_);
  TRACE_EVENT1("omnibox",
               "OmniboxPopupWebUIBaseContent::ReleaseContentsWrapper", "prefix",
               GetMetricPrefix());
  // Runs while this window still embeds the popup, so that the handlers can
  // clean up state they added to this window.
  OmniboxPopupUI::DetachFromWindow(contents_wrapper_->web_contents());
  contents_wrapper_->SetHost(nullptr);
  SetWebContents(nullptr);
  tab_selection_listener_.reset();
  context_menu_.reset();
  pending_context_menu_action_.reset();
  composebox_handler_ready_subscription_ = {};
  webui_context_menu_controller_.reset();
  file_chooser_deactivation_blocker_.reset();
  debounce_resize_timer_.Stop();
  return std::move(contents_wrapper_);
}

bool OmniboxPopupWebUIBaseContent::CanReleaseContentsWrapper() {
  if (!contents_wrapper_ || file_chooser_open_ || context_menu_ ||
      pending_context_menu_action_) {
    return false;
  }
  content::WebContents* web_contents = contents_wrapper_->web_contents();
  if (!web_contents || web_contents->IsLoading() || web_contents->IsCrashed()) {
    return false;
  }
  if (auto* permission_manager =
          permissions::PermissionRequestManager::FromWebContents(web_contents);
      permission_manager && permission_manager->IsRequestInProgress()) {
    return false;
  }
  OmniboxPopupUI* webui_controller = contents_wrapper_->GetWebUIController();
  return webui_controller && webui_controller->CanMoveToAnotherWindow();
}

void OmniboxPopupWebUIBaseContent::AddedToWidget() {
  views::WebView::AddedToWidget();
  // In shadow mode this view spans the shadow margin as well, so rounding it
  // would round the margin box and clip the shadow's outer corners. The page
  // draws the popup's corners itself.
  holder()->SetNativeViewCornerRadii(ShouldDrawShadowInWebUI()
                                         ? gfx::RoundedCornersF()
                                         : GetRoundedCornerRadii());
}

views::FocusTraversable*
OmniboxPopupWebUIBaseContent::GetPaneFocusTraversable() {
  return exit_focus_traversable_ ? exit_focus_traversable_.get()
                                 : views::WebView::GetPaneFocusTraversable();
}

gfx::RoundedCornersF OmniboxPopupWebUIBaseContent::GetRoundedCornerRadii()
    const {
  const float corner_radius =
      views::LayoutProvider::Get()->GetCornerRadiusMetric(
          ChromeShapeContextTokens::kOmniboxExpandedRadius);
  return gfx::RoundedCornersF(top_rounded_corners_ ? corner_radius : 0,
                              top_rounded_corners_ ? corner_radius : 0,
                              corner_radius, corner_radius);
}

bool OmniboxPopupWebUIBaseContent::EscClosesUI() const {
  return true;
}

void OmniboxPopupWebUIBaseContent::OnLocationBarBoundsChanged() {
  // Hosts without a sizer lay out this View themselves, so auto-resize and
  // sizer bounds updates are not used.
  if (!sizer_) {
    return;
  }

  // Track if the location bar width actually changed. This indicates a browser
  // window resize. In that case, bypass the height debouncer to prevent
  // flickering due to being 'behind' during actual resizes with rapid changes.
  const int location_bar_width = location_bar_->BoundsInScreen().width();
  is_window_resizing_ = (location_bar_width != last_location_bar_width_);
  last_location_bar_width_ = location_bar_width;

  int width =
      location_bar_width +
      (is_full_webui_omnibox()
           ? FullWebUIOmniboxFrame::GetLocationBarAlignmentInsets().width()
           : RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets()
                 .width());

  width = std::max(width, sizer_->GetPopupMinimumSize().width());
  if (config_.draw_shadow_in_webui) {
    // The WebView spans the whole widget, shadow margin included, and the
    // page reserves that margin in its own layout. The renderer viewport
    // must match the WebView or the content would be laid out narrower than
    // the widget.
    width += RoundedOmniboxResultsFrame::GetShadowInsets().width();
  }

  // Update the auto-resize limits for WebUI so that the WebUI updates
  // immediately. If deferred, WebUI content relying on '100%' would render
  // using the outdated width. This causes the WebUI to be smaller or bigger
  // than intended.
  gfx::Size min_size(width, 1);
  gfx::Size max_size(width, INT_MAX);
  if (auto* web_contents = GetWrappedWebContents()) {
    if (auto* render_widget_host_view =
            web_contents->GetRenderWidgetHostView()) {
      render_widget_host_view->EnableAutoResize(min_size, max_size);
    }
  }

  // Defer synchronizing the View popup widget (the actual visible popup)
  // bounds until after the location bar finishes its layout pass. This way,
  // the location bar does not overwrite the width and the minimum width is
  // respected.

  if (has_pending_synchronize_) {
    return;
  }
  has_pending_synchronize_ = true;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<OmniboxPopupWebUIBaseContent> self) {
                       if (self) {
                         self->has_pending_synchronize_ = false;
                         self->sizer_->SynchronizePopupBounds();
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

void OmniboxPopupWebUIBaseContent::CloseUI() {
  // If the popup state is not shown, don't take any action. Closing the UI
  // multiple times can result in incorrect state transitions from OnClose.
  if (!is_shown_) {
    return;
  }
  TRACE_EVENT("omnibox", "OmniboxPopupWebUIBaseContent::CloseUI");

  is_shown_ = false;

  // Update the popup state manager that the popup is closing.
  // LocationBarView is subscribed to state changes and will close the widget.
  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);
}

void OmniboxPopupWebUIBaseContent::OnPreHandleEscapeKey() {
  if (content_delegate_) {
    content_delegate_->NotifyEscapeKeyPressed();
  }
}

void OmniboxPopupWebUIBaseContent::ShowUI() {
  // This is a signal from the WebUIContentsWrapper::Host. We use this signal to
  // check if the renderer crashes. If the renderer process has crashed, reset
  // the content URL and create a new renderer.
  if (contents_wrapper_->web_contents() &&
      contents_wrapper_->web_contents()->IsCrashed()) {
    TRACE_EVENT1("omnibox",
                 "OmniboxPopupWebUIBaseContent::ShowUI:RecoverFromCrash",
                 "prefix", GetMetricPrefix());
    base::UmaHistogramBoolean(
        base::StrCat({GetMetricPrefix(), ".CrashRecovery"}), true);
    // A file dialog opened by the crashed page no longer reports back here.
    file_chooser_open_ = false;
    LoadContent();
  } else {
    base::UmaHistogramBoolean(
        base::StrCat({GetMetricPrefix(), ".CrashRecovery"}), false);
  }
  SetWebContents(contents_wrapper_->web_contents());

  // Pre-initialize the presenter's content height and preferred size from
  // RenderWidgetHostView when Full WebUI is enabled.
  //
  // When switching between WebUI popups (e.g. `kFull` <-> `kAim`), the incoming
  // WebContents was already loaded and rendered, with no subsequent DOM
  // changes. Because Blink's auto-resize mechanism suppresses emitting a new
  // `ResizeDueToAutoResize` IPC when the content dimensions have not changed,
  // the presenter's `content_height_` and `views::WebView` preferred size
  // would otherwise remain uninitialized (0). This would leave the popup
  // widget collapsed or cause it to close until a new DOM change occurs.
  //
  // Pre-populating the height directly from `GetViewBounds()` immediately
  // restores the cached height to `views::WebView` and the presenter on show.
  if (is_full_webui_omnibox() && sizer_) {
    if (auto* web_contents = GetWrappedWebContents()) {
      if (auto* rwhv = web_contents->GetRenderWidgetHostView()) {
        gfx::Size view_size = rwhv->GetViewBounds().size();
        if (view_size.height() > 1) {
          SetPreferredSize(view_size);
          sizer_->OnContentHeightChanged(view_size.height());
        }
      }
    }
  }

#if BUILDFLAG(IS_MAC)
  UpdateAutoFill();
#endif

  // The View may have changed, so this reinstates auto-resizing to prevent
  // the omnibox from staying collapsed until a resize is observed.
  OnLocationBarBoundsChanged();

  is_shown_ = true;

  // Mark the WebContents visible so that a frame will be produced for visual
  // state callbacks.
  if (content::WebContents* web_contents = GetWrappedWebContents()) {
    web_contents->WasShown();
  }
}

content::WebContents*
OmniboxPopupWebUIBaseContent::GetAimWebContentsForContextMenu() {
  // The context menu acts on the AI Mode popup, which isn't created for
  // ineligible profiles.
  auto* aim_presenter = presenter_delegate_
                            ? presenter_delegate_->GetOmniboxPopupAimPresenter()
                            : nullptr;
  if (!aim_presenter) {
    return nullptr;
  }
  // The AI Mode popup's content may not exist yet if its creation is deferred.
  return aim_presenter
      ->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kContextMenu)
      ->GetWrappedWebContents();
}

void OmniboxPopupWebUIBaseContent::ShowCustomContextMenu(
    gfx::Point point,
    std::unique_ptr<ui::MenuModel> menu_model) {
  content::WebContents* aim_web_contents = GetAimWebContentsForContextMenu();
  if (!aim_web_contents) {
    return;
  }
  ConvertPointToScreen(this, &point);
  context_menu_ = std::make_unique<OmniboxContextMenu>(
      GetWidget(), presenter_delegate_->GetOmniboxPopupFileSelector(),
      aim_web_contents,
      base::BindRepeating(&OmniboxPopupWebUIBaseContent::OnMenuClosed,
                          base::Unretained(this)));
  context_menu_->RunMenuAt(point, ui::mojom::MenuSourceType::kMouse);
}

void OmniboxPopupWebUIBaseContent::ExecuteContextMenuAction(
    omnibox_popup::mojom::ContextMenuActionPtr action) {
  pending_context_menu_action_.reset();
  composebox_handler_ready_subscription_ = {};
  content::WebContents* aim_web_contents = GetAimWebContentsForContextMenu();
  if (!aim_web_contents) {
    return;
  }
  if (!OmniboxContextMenuController::GetContextualSearchboxHandler(
          aim_web_contents)) {
    // Creating the AI Mode popup on demand only starts its navigation. Wait
    // until the page binds its composebox handler so both input-state
    // validation and Drive uploads have a live handler.
    pending_context_menu_action_ = std::move(action);
    composebox_handler_ready_subscription_ =
        OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
            aim_web_contents)
            ->RegisterComposeboxHandlerReady(base::BindOnce(
                &OmniboxPopupWebUIBaseContent::RunPendingContextMenuAction,
                weak_factory_.GetWeakPtr(), aim_web_contents->GetWeakPtr()));
    return;
  }
  RunContextMenuAction(aim_web_contents, std::move(action));
}

void OmniboxPopupWebUIBaseContent::RunPendingContextMenuAction(
    base::WeakPtr<content::WebContents> aim_web_contents) {
  composebox_handler_ready_subscription_ = {};
  auto action = std::move(pending_context_menu_action_);
  auto* aim_presenter = presenter_delegate_
                            ? presenter_delegate_->GetOmniboxPopupAimPresenter()
                            : nullptr;
  auto* current_aim_content =
      aim_presenter ? aim_presenter->GetWebUIContent() : nullptr;
  if (!action || !aim_web_contents || !current_aim_content ||
      current_aim_content->GetWrappedWebContents() != aim_web_contents.get() ||
      !OmniboxContextMenuController::GetContextualSearchboxHandler(
          aim_web_contents.get())) {
    return;
  }
  RunContextMenuAction(aim_web_contents.get(), std::move(action));
}

void OmniboxPopupWebUIBaseContent::RunContextMenuAction(
    content::WebContents* aim_web_contents,
    omnibox_popup::mojom::ContextMenuActionPtr action) {
  omnibox::InputType input_type = omnibox::InputType::INPUT_TYPE_UNSPECIFIED;
  omnibox::ToolKey tool = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  omnibox::ModelKey model = omnibox::ModelMode::MODEL_MODE_UNSPECIFIED;
  switch (action->which()) {
    case omnibox_popup::mojom::ContextMenuAction::Tag::kInputType:
      input_type = action->get_input_type();
      break;
    case omnibox_popup::mojom::ContextMenuAction::Tag::kTool:
      tool = action->get_tool();
      break;
    case omnibox_popup::mojom::ContextMenuAction::Tag::kModel:
      model = action->get_model();
      break;
  }
  // Replacing an earlier controller is safe: flows it started, like the file
  // picker, are owned by the file selector and only hold weak pointers.
  webui_context_menu_controller_ =
      std::make_unique<OmniboxContextMenuController>(
          presenter_delegate_->GetOmniboxPopupFileSelector(), aim_web_contents);
  webui_context_menu_controller_->ExecuteWebUIMenuAction(input_type, tool,
                                                         model);
}

void OmniboxPopupWebUIBaseContent::ResizeDueToAutoResize(
    content::WebContents* source,
    const gfx::Size& new_size) {
  WebView::ResizeDueToAutoResize(source, new_size);

  // If the resize was triggered by a browser window resize, bypass the
  // height debouncer to resize immediately and keep height/width updates in
  // sync. This prevents flickering during rapid continuous window resizes.
  const bool is_resizing = is_window_resizing_;
  is_window_resizing_ = false;
  if (!sizer_) {
    return;
  }

  if (config_.defer_until_visual_state.has_value() || is_resizing ||
      !config_.debounce_resize) {
    debounce_resize_timer_.Stop();
    sizer_->OnContentHeightChanged(new_size.height());
  } else {
    // Debounce the resize event by 2 frame's time (assuming 60 Hz) to avoid
    // flickering issues when the renderer sends a transient initial size.
    // The issue is manifested as the popup being clipped at the top.
    // This happens when:
    // 1. Widget::Show() is called, then
    // 2. SetBounds() is called with a smaller height.
    // 3. a new frame is not generated timely after resize.
    // As a result, the widget displays an old image that has an taller height,
    // hence clipped.
    //
    // This debouncer suppresses the resize in step #2. The resize comes
    // from the state when the WebUI document briefly contains empty suggestion
    // result.
    //
    // TODO(crbug.com/474369306): there is a race condition between widget show
    // and WebUI document update. The widget is shown too early. Remove the
    // debouncer after making the JS initiate the widget show.
    debounce_resize_timer_.Start(
        FROM_HERE, base::Seconds(2) / 60,
        base::BindOnce(&OmniboxPopupContentSizer::OnContentHeightChanged,
                       base::Unretained(sizer_), new_size.height()));
  }
}

bool OmniboxPopupWebUIBaseContent::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (event.windows_key_code == ui::VKEY_ESCAPE) {
    if (event.GetType() == input::NativeWebKeyboardEvent::Type::kRawKeyDown &&
        content_delegate_) {
      content_delegate_->NotifyEscapeKeyPressed();
    }
    if (EscClosesUI()) {
      return controller_->edit_model()->OnEscapeKeyPressed();
    }
    if (is_full_webui_omnibox()) {
      return true;
    }
  }

  // When the full WebUI Omnibox popup is enabled and focused, the popup widget
  // is active while the parent browser frame is inactive. Forward unhandled
  // keyboard events (excluding Escape, which is handled above and must not
  // trigger `IDC_STOP`) directly to the parent `BrowserView` so browser-level
  // accelerators (e.g., Ctrl+N, Ctrl+T, Ctrl+W) are executed.
  if (is_full_webui_omnibox() && presenter_delegate_ &&
      (event.GetType() == input::NativeWebKeyboardEvent::Type::kRawKeyDown ||
       event.GetType() == input::NativeWebKeyboardEvent::Type::kKeyDown)) {
    views::Widget* location_bar_widget =
        presenter_delegate_->GetLocationBarWidget();
    BrowserView* browser_view =
        location_bar_widget ? BrowserView::GetBrowserViewForNativeWindow(
                                  location_bar_widget->GetNativeWindow())
                            : nullptr;
    if (browser_view &&
        browser_view->AcceleratorPressed(
            ui::GetAcceleratorFromNativeWebKeyboardEvent(event))) {
      return true;
    }
  }

  return unhandled_keyboard_event_handler_.HandleKeyboardEvent(
      event, GetFocusManager());
}

void OmniboxPopupWebUIBaseContent::AdvanceFocus(bool reverse) {
  views::FocusManager* focus_manager = GetFocusManager();
  // Ignore stale async Mojo requests if focus already left this view (or it is
  // not in a widget).
  if (!presenter_delegate_ || !focus_manager ||
      focus_manager->GetFocusedView() != this) {
    return;
  }

  views::View* location_bar_view =
      presenter_delegate_->GetLocationBarFocusRestoreView();
  if (!location_bar_view) {
    return;
  }

  {
    OmniboxPopupFocusTraversable exit_traversable(presenter_delegate_.get());
    base::AutoReset<raw_ptr<views::FocusTraversable>> reset(
        &exit_focus_traversable_, &exit_traversable);
    // Keep focus in the omnibox when nothing outside the location bar can take
    // focus (e.g. a crashed tab on macOS with keyboard navigation off), so
    // wrap-around neither refocuses `location_bar_view` nor runs Tab-out
    // teardown.
    views::View* next_view = focus_manager->GetNextFocusableView(
        this, nullptr, reverse, /*dont_loop=*/false);
    if (!next_view || next_view == this ||
        location_bar_view->Contains(next_view)) {
      return;
    }
    focus_manager->AdvanceFocus(reverse);
  }

  // Tabbing out keeps the user's draft, like `BlurOmnibox()`, e.g. an inline
  // autocompletion that's still shown after the dropdown closed.
  OmniboxPopupViewFullWebUI::AcceptDraftForBlur(*controller_->edit_model());
  const bool user_input_in_progress =
      controller_->edit_model()->user_input_in_progress();
  const std::u16string& user_text = controller_->edit_model()->user_text();
  if (!user_input_in_progress || user_text.empty()) {
    controller_->edit_model()->Revert();
    CloseUI();
  }
  controller_->edit_model()->OnKillFocus();
  if (location_bar_ && location_bar_->GetOmniboxPopupView()) {
    location_bar_->GetOmniboxPopupView()->OnBlur();
  }
}

void OmniboxPopupWebUIBaseContent::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Handle the media access requests for voice search by routing them through
  // `MediaCaptureDevicesDispatcher`.
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), /*extension=*/nullptr);
}

void OmniboxPopupWebUIBaseContent::SetContentURL(std::string_view url) {
  content_url_ = GURL(url);
  if (contents_wrapper_) {
    AdoptContents();
    return;
  }
  LoadContent();
}

void OmniboxPopupWebUIBaseContent::LoadContent() {
  TRACE_EVENT1("omnibox",
               perfetto::DynamicString(base::StrCat(
                   {"OmniboxPopupWebUIBaseContent::LoadContent:",
                    GetMetricPrefix()})),
               "url", content_url_.spec());
  CHECK(!content_url_.is_empty(), base::NotFatalUntil::M162);
  contents_wrapper_ = std::make_unique<WebUIContentsWrapperT<OmniboxPopupUI>>(
      content_url_, location_bar_->GetProfile(), IDS_TASK_MANAGER_OMNIBOX,
      EscClosesUI());
  BindContentsToWindow();
}

void OmniboxPopupWebUIBaseContent::AdoptContents() {
  TRACE_EVENT1("omnibox", "OmniboxPopupWebUIBaseContent::AdoptContents",
               "prefix", GetMetricPrefix());
  // Only browser windows exchange popups.
  CHECK(location_bar_->GetBrowser());
  BindContentsToWindow();
  // The released WebContents still takes its colors from the old window.
  if (views::Widget* location_bar_widget =
          presenter_delegate_->GetLocationBarWidget()) {
    GetWebContents()->SetColorProviderSource(location_bar_widget);
  }
}

void OmniboxPopupWebUIBaseContent::BindContentsToWindow() {
  contents_wrapper_->SetHost(weak_factory_.GetWeakPtr());
  SetWebContents(contents_wrapper_->web_contents());
  if (config_.evict_on_hide) {
    if (auto* rwhv =
            contents_wrapper_->web_contents()->GetRenderWidgetHostView()) {
      rwhv->SetEvictOnHide(true);
    }
  }
  // LocationBarView can be instantiated in windows that do not have a
  // Browser object (i.e Captive Portal). In that case, features depending on
  // the browser are not supported and should be skipped.
  BrowserWindowInterface* browser = location_bar_->GetBrowser();
  if (browser) {
    tab_selection_listener_ =
        std::make_unique<OmniboxPopupTabSelectionListener>(
            weak_factory_.GetWeakPtr(), browser->GetTabStripModel());
  }
  // The one attach path for a new page and for an adopted one, whose window
  // session it updates for this window.
  OmniboxPopupUI::AttachToWindow(GetWebContents(),
                                 {.omnibox_controller = controller_,
                                  .browser_window = browser,
                                  .searchbox_delegate = content_delegate_});
  OmniboxPopupWebContentsHelper::FromWebContents(GetWebContents())
      ->set_advance_focus_callback(
          base::BindRepeating(&OmniboxPopupWebUIBaseContent::AdvanceFocus,
                              weak_factory_.GetWeakPtr()));
  OmniboxPopupWebContentsHelper::FromWebContents(GetWebContents())
      ->set_context_menu_action_callback(base::BindRepeating(
          &OmniboxPopupWebUIBaseContent::ExecuteContextMenuAction,
          weak_factory_.GetWeakPtr()));

  // Set ViewType::kComponent so `ChromeSpeechRecognitionManagerDelegate`
  // allows speech recognition in `CheckRenderFrameType()`.
  extensions::SetViewType(contents_wrapper_->web_contents(),
                          extensions::mojom::ViewType::kComponent);
  // Create PermissionRequestManager explicitly for this WebContents.
  // The permission bubble will anchor to the browser window via
  // BrowserWindowInterface.
  permissions::PermissionRequestManager::CreateForWebContents(GetWebContents());

  OnLocationBarBoundsChanged();
  GetWebContents()->WasHidden();
}

#if BUILDFLAG(IS_MAC)
void OmniboxPopupWebUIBaseContent::UpdateAutoFill() {
  auto* web_contents = GetWebContents();
  if (!web_contents) {
    return;
  }
  if (auto* view = web_contents->GetRenderWidgetHostView()) {
    view->SetSupportsAutoFill(!features::IsMenuSimplificationEnabled());
  }
}
#endif

void OmniboxPopupWebUIBaseContent::Detach() {
  if (base::FeatureList::IsEnabled(
          omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady)) {
    if (auto* web_contents = GetWebContents()) {
      if (auto* rwh =
              web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost()) {
        // Forward a mouse leave event to clear any hover states when the popup
        // is detached so suggestions do not stay visually hovered on restore.
        blink::WebMouseEvent mouse_event(
            blink::WebInputEvent::Type::kMouseLeave,
            blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
        rwh->ForwardMouseEvent(mouse_event);
      }
      // For popups that don't receive focus (ex: Classic WebUI Omnibox Popup),
      // clear any focused element so stale focus states are not retained.
      if (content_delegate_ && !content_delegate_->ShouldReceiveFocus()) {
        web_contents->ClearFocusedElement();
      }
    }
  }
  if (!config_.detach_on_hide) {
    return;
  }
  if (content_delegate_->IsShown()) {
    return;
  }

  // Avoid color mode flicking.
  // When a widget destroy-on-hide flag is enabled the widget is destroyed on
  // hide, then the Webcontents will fall back to use system's
  // color mode, which can be different from the browser's color mode.
  views::Widget* location_bar_widget =
      presenter_delegate_->GetLocationBarWidget();
  if (GetWebContents() && location_bar_widget) {
    GetWebContents()->SetColorProviderSource(location_bar_widget);
  }

  // This removes the content from being considered for rendering by the
  // compositor while the popup is closed. The content is re-inserted right
  // before the view is displayed. This has the effect of tossing out old,
  // stale content in order to eliminiate it from being briefly displayed
  // while the new content is rendered. This improves visual performance
  // by eliminating that jank and stutter.
  // Under the hood, this forces the contents to clear the SurfaceId to keep
  // the GPU from embedding the content. By not deleting the contents we keep
  // the renderer alive, so when it is re-displayed it is much faster.
  SetWebContents(nullptr);
}

content::WebContents* OmniboxPopupWebUIBaseContent::GetWrappedWebContents() {
  return contents_wrapper_ ? contents_wrapper_->web_contents() : nullptr;
}

void OmniboxPopupWebUIBaseContent::HideUI() {
  if (content::WebContents* web_contents = GetWrappedWebContents()) {
    web_contents->WasHidden();
  }
  Clear();
}

bool OmniboxPopupWebUIBaseContent::CompletedFirstVisuallyNonEmptyPaint() {
  // Read the wrapped contents, since `GetWebContents()` creates new contents
  // while the popup is hidden and its contents are detached.
  content::WebContents* web_contents = GetWrappedWebContents();
  return web_contents && web_contents->CompletedFirstVisuallyNonEmptyPaint();
}

void OmniboxPopupWebUIBaseContent::OnMenuClosed() {
  if (context_menu_) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(context_menu_));
  }
  OnContextMenuClosed();
  // Synthesize a mouse leave event from the context menu to trigger
  // re-rendering of the web ui pop up state. This is to ensure entrypoint
  // button to the context menu does not get stuck in the :hover state.
  if (auto* web_contents = GetWebContents()) {
    if (auto* rwh =
            web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost()) {
      blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseLeave,
                                       blink::WebInputEvent::kNoModifiers,
                                       base::TimeTicks::Now());
      rwh->ForwardMouseEvent(mouse_event);
    }
  }
}

void OmniboxPopupWebUIBaseContent::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  if (browser_shutdown::HasShutdownStarted()) {
    return;
  }

  TRACE_EVENT_INSTANT2(
      "omnibox",
      "OmniboxPopupWebUIBaseContent::PrimaryMainFrameRenderProcessGone",
      TRACE_EVENT_SCOPE_GLOBAL, "status", static_cast<int>(status),
      "was_shown", is_shown_);

  base::UmaHistogramEnumeration(
      base::StrCat({GetMetricPrefix(), ".RendererProcessGoneStatus"}), status,
      base::TERMINATION_STATUS_MAX_ENUM);
}

namespace {

// Proxies FileSelectListener to release the deactivation blocker when the file
// dialog closes.
class PopupFileSelectListenerProxy : public content::FileSelectListener {
 public:
  PopupFileSelectListenerProxy(
      scoped_refptr<content::FileSelectListener> listener,
      base::OnceClosure on_done)
      : listener_(std::move(listener)), on_done_(std::move(on_done)) {}

  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    if (listener_) {
      listener_->FileSelected(std::move(files), base_dir, mode);
    }
    if (on_done_) {
      std::move(on_done_).Run();
    }
  }

  void FileSelectionCanceled() override {
    if (listener_) {
      listener_->FileSelectionCanceled();
    }
    if (on_done_) {
      std::move(on_done_).Run();
    }
  }

 private:
  ~PopupFileSelectListenerProxy() override = default;
  scoped_refptr<content::FileSelectListener> listener_;
  base::OnceClosure on_done_;
};

}  // namespace

void OmniboxPopupWebUIBaseContent::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  file_chooser_open_ = true;
  // Prevent focus-loss events from closing the popup when the file dialog
  // opens.
  if (content_delegate_) {
    file_chooser_deactivation_blocker_ =
        content_delegate_->CreateDeactivationBlocker();
  }

  // Wrap the listener to release the deactivation blocker when the dialog
  // closes.
  auto proxy_listener = base::MakeRefCounted<PopupFileSelectListenerProxy>(
      std::move(listener),
      base::BindOnce(&OmniboxPopupWebUIBaseContent::OnFileChooserClosed,
                     weak_factory_.GetWeakPtr()));

  FileSelectHelper::RunFileChooser(render_frame_host, std::move(proxy_listener),
                                   params);
}

void OmniboxPopupWebUIBaseContent::OnFileChooserClosed() {
  file_chooser_open_ = false;
  if (content_delegate_) {
    content_delegate_->OnFileSelectionClosed();
  }
  // Release the deactivation blocker since the file chooser has been closed.
  file_chooser_deactivation_blocker_.reset();
}

bool OmniboxPopupWebUIBaseContent::ShouldApplyHeightWorkarounds() const {
  return !content_delegate_ || config_.height_workarounds;
}

bool OmniboxPopupWebUIBaseContent::ShouldSizeWebViewToPreferredHeight() const {
  return content_delegate_ && config_.size_webview_to_preferred_height;
}

bool OmniboxPopupWebUIBaseContent::ShouldDrawShadowInWebUI() const {
  return content_delegate_ && config_.draw_shadow_in_webui;
}

bool OmniboxPopupWebUIBaseContent::is_full_webui_omnibox() const {
  return presenter_delegate_ && presenter_delegate_->is_full_webui_omnibox();
}

BEGIN_METADATA(OmniboxPopupWebUIBaseContent)
END_METADATA
