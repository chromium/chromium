// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/picture_in_picture/document_pip_host.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/cancelable_callback.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views_context.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_contents_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_dialog_manager_delegate.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_frame_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_widget_delegate.h"
#include "chrome/browser/ui/views/picture_in_picture/picture_in_picture_tucker.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/permissions/permission_request_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/buildflags/buildflags.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/frame_view.h"
#include "ui/views/window/non_client_view.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_WIN)
#include "chrome/browser/picture_in_picture/picture_in_picture_widget_fade_animator.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/public/cpp/window_properties.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_tab_helper.h"
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/views/picture_in_picture/document_pip_native_widget_mac.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/picture_in_picture/document_pip_native_widget_aura_linux.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/views/picture_in_picture/document_pip_native_widget_win.h"
#include "content/public/browser/desktop_capture_pip_utils.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_extension_web_contents_observer.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_base_window.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_window_controller.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/zoom/zoom_controller.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/view_type.mojom.h"
#endif

namespace {

// Match BrowserViewLayoutImpl's overlap of the divider above the contents.
constexpr int kConstrainedWindowOverlap = 3;

// Resolves the extension (if any) that owns `security_origin`, mirroring
// Browser::GetExtensionForOrigin so media-capture requests from extension
// pages are attributed to the right extension.
const extensions::Extension* GetExtensionForOrigin(
    Profile* profile,
    const GURL& security_origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!security_origin.SchemeIs(extensions::kExtensionScheme)) {
    return nullptr;
  }

  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->enabled_extensions().GetByID(
          security_origin.GetHost());
  CHECK(extension, base::NotFatalUntil::M162);
  return extension;
#else
  return nullptr;
#endif
}

// Stores a back-pointer from a Document PiP child WebContents to its host, so
// the content-settings refresh path can find the host given the captured child
// WebContents. Attached to the child in CreatePipWidget.
class DocumentPipHostBackPointer
    : public content::WebContentsUserData<DocumentPipHostBackPointer> {
 public:
  DocumentPipHost* host() { return host_; }

 private:
  friend class content::WebContentsUserData<DocumentPipHostBackPointer>;

  DocumentPipHostBackPointer(content::WebContents* child_web_contents,
                             DocumentPipHost* host)
      : content::WebContentsUserData<DocumentPipHostBackPointer>(
            *child_web_contents),
        host_(host) {}

  const raw_ptr<DocumentPipHost> host_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(DocumentPipHostBackPointer);

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(DocumentPipHost);

// Suppresses the title bar context menu with a controller that shows nothing.
// On Linux, WindowEventFilterLinux::OnClickedCaption() checks for it before
// showing the window manager's menu. On Windows, when !UsesNativeSystemMenu(),
// HWNDMessageHandler does not capture the mouse on WM_NCRBUTTONDOWN.
// Widget::OnMouseEvent() captures it only if the NonClientView handles the
// press, which a ContextMenuController makes it do. Without capture, the
// release arrives as WM_NCRBUTTONUP rather than the WM_RBUTTONUP that
// HWNDMessageHandler handles for the custom menu, and reaches DefWindowProc().
class DocumentPipHost::NoOpContextMenuController
    : public views::ContextMenuController {
 public:
  NoOpContextMenuController() = default;
  NoOpContextMenuController(const NoOpContextMenuController&) = delete;
  NoOpContextMenuController& operator=(const NoOpContextMenuController&) =
      delete;
  ~NoOpContextMenuController() override = default;

 private:
  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override {}
};

class DocumentPipHost::ExclusiveAccessContextImpl
    : public ExclusiveAccessContext,
      public ExclusiveAccessBubbleViewsContext,
      public ui::AcceleratorProvider {
 public:
  explicit ExclusiveAccessContextImpl(DocumentPipHost& host) : host_(host) {}
  ExclusiveAccessContextImpl(const ExclusiveAccessContextImpl&) = delete;
  ExclusiveAccessContextImpl& operator=(const ExclusiveAccessContextImpl&) =
      delete;
  ~ExclusiveAccessContextImpl() override = default;

  void RepositionBubble() {
    if (exclusive_access_bubble_) {
      exclusive_access_bubble_->RepositionIfVisible();
    }
  }

  // ExclusiveAccessContext:
  Profile* GetProfile() override { return host_->GetProfile(); }
  bool IsFullscreen() const override { return false; }
  void EnterFullscreen(const url::Origin&,
                       ExclusiveAccessBubbleType,
                       FullscreenTabParams) override {}
  void ExitFullscreen() override {}
  void UpdateExclusiveAccessBubble(
      const ExclusiveAccessBubbleParams& params,
      ExclusiveAccessBubbleHideCallback first_hide_callback) override {
    if (params.type == EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE &&
        !params.has_download) {
      if (exclusive_access_bubble_ && destroy_bubble_.IsCancelled()) {
        // The bubble's presentation watchdog can call back here. Defer deletion
        // until its stack unwinds, as BrowserView does. The closure is
        // cancelled when this context is destroyed.
        destroy_bubble_.Reset(base::BindOnce(
            &ExclusiveAccessContextImpl::DestroyAnyExclusiveAccessBubble,
            base::Unretained(this)));
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, destroy_bubble_.callback());
        exclusive_access_bubble_->HideImmediately();
      }
      // Either callback can synchronously close the host and destroy this
      // context, so do not access members after hiding the bubble.
      if (first_hide_callback) {
        std::move(first_hide_callback)
            .Run(ExclusiveAccessBubbleHideReason::kNotShown);
      }
      return;
    }

    const bool was_closing = !destroy_bubble_.IsCancelled();
    destroy_bubble_.Cancel();
    if (exclusive_access_bubble_) {
      auto updated_params = params;
      // A fading-out bubble is still visible, but must restart its animation
      // and hide callback even when the lock type and origin are unchanged.
      updated_params.force_update |= was_closing;
      exclusive_access_bubble_->Update(updated_params,
                                       std::move(first_hide_callback));
    } else {
      exclusive_access_bubble_ = std::make_unique<ExclusiveAccessBubbleViews>(
          this, params, std::move(first_hide_callback));
      // The bubble animates its own opacity; its native popup must not start a
      // second visibility animation when the window-owned bubble is destroyed.
      exclusive_access_bubble_->GetView()
          ->GetWidget()
          ->SetVisibilityChangedAnimationsEnabled(false);
    }
  }
  bool IsExclusiveAccessBubbleDisplayed() const override {
    return exclusive_access_bubble_ && (exclusive_access_bubble_->IsShowing() ||
                                        exclusive_access_bubble_->IsVisible());
  }
  void OnExclusiveAccessUserInput() override {
    if (exclusive_access_bubble_) {
      exclusive_access_bubble_->OnUserInput();
    }
  }
  content::WebContents* GetWebContentsForExclusiveAccess() override {
    return host_->GetChildWebContents();
  }
  bool CanUserEnterFullscreen() const override { return false; }
  bool CanUserExitFullscreen() const override { return true; }

  // ExclusiveAccessBubbleViewsContext:
  ExclusiveAccessManager* GetExclusiveAccessManager() override {
    return &exclusive_access_manager_;
  }
  ui::AcceleratorProvider* GetAcceleratorProvider() override { return this; }
  gfx::NativeView GetBubbleParentView() const override {
    return host_->GetWidget()->GetNativeView();
  }
  gfx::Rect GetClientAreaBoundsInScreen() const override {
    return host_->GetWidget()->GetClientAreaBoundsInScreen();
  }
  bool IsImmersiveModeEnabled() const override { return false; }
  gfx::Rect GetTopContainerBoundsInScreen() override { return {}; }
  void DestroyAnyExclusiveAccessBubble() override {
    destroy_bubble_.Cancel();
    exclusive_access_bubble_.reset();
  }

  // ui::AcceleratorProvider:
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override {
    return ::GetAcceleratorForCommandId(command_id, accelerator);
  }

 private:
  const raw_ref<DocumentPipHost> host_;
  ExclusiveAccessManager exclusive_access_manager_{this};
  std::unique_ptr<ExclusiveAccessBubbleViews> exclusive_access_bubble_;
  base::CancelableOnceClosure destroy_bubble_;
};

#if BUILDFLAG(IS_WIN)
// Forwards the content layer's screen-capture exclusion state to the PiP
// widget. BrowserView does the same for Browser-backed Document PiP windows.
// There is no `kExcludePipFromScreenCapture` check here: with the feature
// disabled, the content API reports "not excluded" and never notifies.
class DocumentPipHost::PipExclusionObserverImpl
    : public content::desktop_capture::PipScreenCaptureExclusionObserver {
 public:
  explicit PipExclusionObserverImpl(views::Widget& widget) : widget_(widget) {
    content::desktop_capture::AddPipExclusionObserver(this);
    // The opener can already be capturing when the PiP window opens.
    widget_->SetExcludeFromScreenCapture(
        content::desktop_capture::IsPipExcludedFromScreenCapture());
  }
  PipExclusionObserverImpl(const PipExclusionObserverImpl&) = delete;
  PipExclusionObserverImpl& operator=(const PipExclusionObserverImpl&) = delete;
  ~PipExclusionObserverImpl() override {
    content::desktop_capture::RemovePipExclusionObserver(this);
  }

  // content::desktop_capture::PipScreenCaptureExclusionObserver:
  void OnExcludeFromScreenCaptureChanged(bool is_excluded) override {
    widget_->SetExcludeFromScreenCapture(is_excluded);
  }

 private:
  const raw_ref<views::Widget> widget_;
};
#endif  // BUILDFLAG(IS_WIN)

DocumentPipHost::DocumentPipHost(content::WebContents* opener_web_contents)
    : content::WebContentsUserData<DocumentPipHost>(*opener_web_contents),
      content::WebContentsObserver(opener_web_contents),
      context_menu_controller_(std::make_unique<NoOpContextMenuController>()) {}

DocumentPipHost::~DocumentPipHost() {
  ClosePipWindow();
}

bool DocumentPipHost::CreateAndShowPipWindow(
    std::unique_ptr<content::WebContents> child_web_contents,
    blink::mojom::PictureInPictureWindowOptions pip_options,
    const gfx::Rect& initial_bounds,
    DocumentPipShowMode show_mode) {
  // Avoid creating a second widget if one already exists.
  if (widget_) {
    return false;
  }

  CHECK(child_web_contents);
  pip_options_ = std::move(pip_options);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  session_id_ = SessionID::NewUnique();
  extensions::SetViewType(child_web_contents.get(),
                          extensions::mojom::ViewType::kTabContents);
#endif

  // --- Child WebContents setup ---

  // Let the content-settings refresh path find this host from the captured
  // (child) WebContents. Must precede the ownership transfer below.
  DocumentPipHostBackPointer::CreateForWebContents(child_web_contents.get(),
                                                   this);

  widget_delegate_ = std::make_unique<DocumentPipWidgetDelegate>(
      this, std::move(child_web_contents));

  // DocumentPipContentsView (a views::WebView) makes itself the child's
  // delegate in SetOwnedWebContents(). Re-assign the host so PiP-specific
  // WebContentsDelegate behavior (e.g. GetJavaScriptDialogManager()) is routed
  // here instead of to the WebView.
  GetChildWebContents()->SetDelegate(this);

  // --- Widget creation ---

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  // The Widget keeps only a raw pointer to the delegate. `widget_delegate_`
  // retains ownership (CLIENT_OWNS_WIDGET without SetOwnedByWidget()).
  params.delegate = widget_delegate_.get();
  params.z_order = ui::ZOrderLevel::kFloatingWindow;
  params.visible_on_all_workspaces = true;
  params.remove_standard_frame = true;
  // `initial_bounds` carries the opener's display origin, so the window opens
  // on the opener's monitor rather than the primary display.
  params.bounds = initial_bounds;

#if BUILDFLAG(IS_LINUX)
  widget_ = CreateDocumentPipWidgetLinux(this, params);
#elif BUILDFLAG(IS_WIN)
  widget_ = CreateDocumentPipWidgetWin(params);
#else
  widget_ = std::make_unique<views::Widget>();
#endif
#if BUILDFLAG(IS_MAC)
  // Use the default macOS styling (rounded corners and drop shadow) to match
  // the Browser-backed Document PiP window. The Widget takes ownership of the
  // native widget; its delegate is `widget_`, so it cannot outlive the widget.
  params.native_widget = new DocumentPipNativeWidgetMac(widget_.get());
#endif
  widget_->Init(std::move(params));

  widget_->non_client_view()->set_context_menu_controller(
      context_menu_controller_.get());

#if BUILDFLAG(IS_CHROMEOS)
  // Let ash manage the window like the video PiP window. Auto layout is off by
  // default for Document PiP, so the window stays where it is placed.
  if (ash::features::IsPipAutoLayoutToggleEnabled()) {
    aura::Window* window = widget_->GetNativeWindow();
    window->SetProperty(ash::kPipParamsKey,
                        ash::PipParams{.auto_layout = false,
                                       .activatable = true,
                                       .double_tap_to_resize = false});
    window->SetProperty(ash::kWindowPipTypeKey, true);
  }
#endif

  // --- Observers and helpers (require the initialized widget) ---

  widget_observation_.Observe(widget_.get());
  if (auto* contents_view = widget_delegate_->GetDocumentPipContentsView()) {
    contents_view_observation_.Observe(contents_view);
  }

#if BUILDFLAG(IS_WIN)
  // Created before the window is shown, so that a capture that is already
  // running never sees it.
  pip_exclusion_observer_ =
      std::make_unique<PipExclusionObserverImpl>(*widget_);
#endif

  // Honor a requested inner (web-contents) size. Must run after Init(), which
  // applies the InitParams bounds last: doing this from the frame view's
  // AddedToWidget() (mid-Init) would be clobbered, leaving the window one
  // top-bar height too short. Mirrors the Browser-backed recompute in
  // PictureInPictureBrowserFrameView::OnBrowserViewInitialized.
  if (auto* frame_view = views::AsViewClass<DocumentPipFrameView>(
          widget_->non_client_view()->frame_view())) {
    frame_view->UpdateWindowBoundsForRequestedInnerSize();
  }

  // Grow/reposition the window for dialogs parented to it instead of clipping
  // them. Reset in ClosePipWindow() before the widget is destroyed.
  child_dialog_observer_helper_ =
      std::make_unique<PipChildDialogObserverHelper>(this);

  // Route external close paths (OS close button, DialogDelegate, etc.) through
  // our teardown logic. Safe: `this` owns `widget_`, so the callback cannot
  // outlive the host.
  widget_->MakeCloseSynchronous(base::BindOnce(
      &DocumentPipHost::OnWidgetCloseRequested, base::Unretained(this)));

  // The child is not a tab, so TabHelpers never runs for it; wire up the
  // helpers it needs directly. Requires `widget_` because the dialog manager
  // anchors to it.
  CreateChildWebContentsHelpers(GetChildWebContents());

  exclusive_access_context_ =
      std::make_unique<ExclusiveAccessContextImpl>(*this);

  interactive_resize_in_progress_ = false;
  last_widget_bounds_ = widget_->GetWindowBoundsInScreen();
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  window_controller_ =
      std::make_unique<extensions::DocumentPipWindowController>(
          *this, std::make_unique<DocumentPipBaseWindow>(*widget_),
          session_id_);
#endif

  // --- Show ---

  restore_focus_on_activation_ = true;
  PictureInPictureWindowManager::GetInstance()->OnPictureInPictureWindowShown(
      this);
#if !BUILDFLAG(IS_WIN)
  // Resizable Windows PiP widgets cannot be translucent.
  fade_animator_ = std::make_unique<PictureInPictureWidgetFadeAnimator>();
  fade_animator_->AnimateShowWindow(
      widget_.get(), PictureInPictureWidgetFadeAnimator::WidgetShowType::kNone);
#endif
  switch (show_mode) {
    case DocumentPipShowMode::kInactive:
      widget_->ShowInactive();
      break;
    case DocumentPipShowMode::kActivate:
      widget_->Show();
      break;
    case DocumentPipShowMode::kActivateAndFocus:
      // Match ScopedBrowserShower's user-gesture handling for Browser-backed
      // windows rather than relying on native activation alone.
      widget_->Show();
      GetChildWebContents()->Focus();
      widget_->Activate();
      break;
  }
  return true;
}

void DocumentPipHost::Close() {
  ClosePipWindow();
}

base::WeakPtr<DocumentPipHost> DocumentPipHost::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

Profile* DocumentPipHost::GetProfile() {
  return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
}

content::WebContents* DocumentPipHost::GetOpenerWebContents() {
  return web_contents();
}

content::WebContents* DocumentPipHost::GetChildWebContents() {
  // The child is owned by the DocumentPipContentsView (a views::WebView)
  // inside the widget.
  if (widget_delegate_) {
    if (auto* contents_view = widget_delegate_->GetDocumentPipContentsView()) {
      return contents_view->web_contents();
    }
  }
  return nullptr;
}

views::Widget* DocumentPipHost::GetWidget() {
  return widget_.get();
}

ExclusiveAccessManager* DocumentPipHost::GetExclusiveAccessManager() {
  return exclusive_access_context_
             ? exclusive_access_context_->GetExclusiveAccessManager()
             : nullptr;
}

const blink::mojom::PictureInPictureWindowOptions&
DocumentPipHost::GetPipOptions() const {
  return pip_options_;
}

// static
DocumentPipHost* DocumentPipHost::FromChildWebContents(
    content::WebContents* child_web_contents) {
  if (!child_web_contents) {
    return nullptr;
  }
  auto* back_pointer =
      DocumentPipHostBackPointer::FromWebContents(child_web_contents);
  return back_pointer ? back_pointer->host() : nullptr;
}

void DocumentPipHost::UpdateContentSettingsIcons() {
  if (!widget_) {
    return;
  }
  views::NonClientView* const non_client_view = widget_->non_client_view();
  if (!non_client_view) {
    return;
  }
  views::AsViewClass<DocumentPipFrameView>(non_client_view->frame_view())
      ->UpdateContentSettingsIcons();
}

// =============================================================================
// WebContentsObserver (observing the opener)
// =============================================================================

void DocumentPipHost::PrimaryPageChanged(content::Page& page) {
  // The opener navigated to a new primary page; close the PiP window.
  ClosePipWindow();
}

void DocumentPipHost::TitleWasSet(content::NavigationEntry* entry) {
  if (widget_) {
    widget_->UpdateWindowTitle();
  }
}

// =============================================================================
// WebContentsDelegate - Navigation & State
// =============================================================================

blink::mojom::DisplayMode DocumentPipHost::GetDisplayMode(
    const content::WebContents* web_contents) {
  return blink::mojom::DisplayMode::kPictureInPicture;
}

void DocumentPipHost::CloseContents(content::WebContents* source) {
  // The child WebContents requested closure. Tear down the PiP window and
  // child, but keep DocumentPipHost alive on the opener.
  ClosePipWindow();
}

void DocumentPipHost::NavigationStateChanged(
    content::WebContents* source,
    content::InvalidateTypes changed_flags) {
  // Refresh window metadata without using the child page's title.
  if (widget_ && (changed_flags & content::INVALIDATE_TYPE_TITLE)) {
    widget_->UpdateWindowTitle();
  }
}

void DocumentPipHost::LoadingStateChanged(content::WebContents* source,
                                          bool should_show_loading_ui) {
  // No loading indicator in PiP - intentional no-op.
}

void DocumentPipHost::VisibleSecurityStateChanged(
    content::WebContents* source) {
  // This fires for the child WebContents.
  // The frame view's origin chip displays the opener's security state, not
  // the child's, so no update is needed here. The existing Browser-based PiP
  // path likewise does not react to this callback.
}

// =============================================================================
// WebContentsDelegate - Window Activation & Bounds
// =============================================================================

void DocumentPipHost::ActivateContents(content::WebContents* contents) {
  if (widget_) {
    widget_->Activate();
  }
}

bool DocumentPipHost::IsContentsActive(content::WebContents* contents) {
  // PiP has a single WebContents - it is always "active".
  return true;
}

void DocumentPipHost::SetContentsBounds(content::WebContents* source,
                                        const gfx::Rect& bounds) {
  // Record feature usage for window.moveTo()/resizeTo() calls, aligned with
  // Browser::SetContentsBounds which records the same metrics for all
  // non-normal browser types including TYPE_FLOATING.
  std::vector<blink::mojom::WebFeature> features = {
      blink::mojom::WebFeature::kMovedOrResizedPopup};
  if (creation_timer_.Elapsed() > base::Seconds(2)) {
    features.push_back(
        blink::mojom::WebFeature::kMovedOrResizedPopup2sAfterCreation);
  }
  page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
      source->GetPrimaryMainFrame(), std::move(features));

  if (widget_) {
    widget_->SetBounds(bounds);
  }
}

// =============================================================================
// WebContentsDelegate - UI Events & Input
// =============================================================================

void DocumentPipHost::UpdateTargetURL(content::WebContents* source,
                                      const GURL& url) {
  // No status bar in PiP - intentional no-op.
}

void DocumentPipHost::ContentsMouseEvent(content::WebContents* source,
                                         const ui::Event& event) {
  if (event.type() != ui::EventType::kMouseEntered &&
      event.type() != ui::EventType::kMouseExited && !event.IsSynthesized()) {
    GetExclusiveAccessManager()->OnUserInput();
  }
}

content::KeyboardEventProcessingResult DocumentPipHost::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (GetExclusiveAccessManager()->HandleUserKeyEvent(event)) {
    return content::KeyboardEventProcessingResult::HANDLED;
  }
  return content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool DocumentPipHost::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  // No browser chrome accelerators in PiP. Unhandled keyboard events from
  // the renderer are dropped.
  return false;
}

bool DocumentPipHost::TakeFocus(content::WebContents* source, bool reverse) {
  // PiP has a single content area - nothing else to focus.
  return false;
}

void DocumentPipHost::RequestPointerLock(content::WebContents* web_contents,
                                         bool user_gesture,
                                         bool last_unlocked_by_target) {
  GetExclusiveAccessManager()->pointer_lock_controller()->RequestToLockPointer(
      web_contents, user_gesture, last_unlocked_by_target);
}

void DocumentPipHost::LostPointerLock() {
  GetExclusiveAccessManager()
      ->pointer_lock_controller()
      ->ExitExclusiveAccessToPreviousState();
}

void DocumentPipHost::RequestKeyboardLock(content::WebContents* web_contents,
                                          bool esc_key_locked) {
  GetExclusiveAccessManager()->keyboard_lock_controller()->RequestKeyboardLock(
      web_contents, esc_key_locked);
}

void DocumentPipHost::CancelKeyboardLockRequest(
    content::WebContents* web_contents) {
  GetExclusiveAccessManager()
      ->keyboard_lock_controller()
      ->CancelKeyboardLockRequest(web_contents);
}

// =============================================================================
// WebContentsDelegate - New Windows & Popups
// =============================================================================

content::WebContents* DocumentPipHost::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // Forward popups to the opener's delegate so they open in the opener
  // browser, matching existing Browser-backed PiP behavior.
  content::WebContents* opener = GetOpenerWebContents();
  if (opener && opener->GetDelegate()) {
    return opener->GetDelegate()->AddNewContents(
        opener, std::move(new_contents), target_url, disposition,
        window_features, user_gesture, was_blocked);
  }
  // Opener is gone - block the popup.
  if (was_blocked) {
    *was_blocked = true;
  }
  return nullptr;
}

content::WebContents* DocumentPipHost::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (params.disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DocumentPipHost::ClosePipWindow,
                                  weak_factory_.GetWeakPtr()));
    return nullptr;
  }

  // Redirect cross-window navigations to the opener browser.
  content::WebContents* opener = GetOpenerWebContents();
  if (opener && opener->GetDelegate()) {
    return opener->GetDelegate()->OpenURLFromTab(
        opener, params, std::move(navigation_handle_callback));
  }
  return nullptr;
}

bool DocumentPipHost::IsWebContentsCreationOverridden(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    content::mojom::WindowContainerType window_container_type,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url) {
  // Allow WebContents creation - popups are forwarded to the opener
  // in AddNewContents().
  return false;
}

void DocumentPipHost::WebContentsCreated(
    content::WebContents* source_contents,
    const content::GlobalRenderFrameHostId& opener_id,
    const std::string& frame_name,
    const GURL& target_url,
    content::WebContents* new_contents) {
  // No-op - popup tracking is handled by AddNewContents.
}

// =============================================================================
// WebContentsDelegate - Dialogs & Logging
// =============================================================================

content::JavaScriptDialogManager* DocumentPipHost::GetJavaScriptDialogManager(
    content::WebContents* source) {
  // Returns the DocumentPipDialogManagerDelegate-backed manager attached in
  // CreateAndShowPipWindow(). The content layer auto-suppresses dialogs if this
  // returns null.
  return javascript_dialogs::TabModalDialogManager::FromWebContents(source);
}

bool DocumentPipHost::DidAddMessageToConsole(
    content::WebContents* source,
    blink::mojom::ConsoleMessageLevel log_level,
    const std::u16string& message,
    int32_t line_no,
    const std::u16string& source_id) {
  // Don't consume the message - let the default logging mechanism handle it.
  return false;
}

// =============================================================================
// WebContentsDelegate - Window Properties & Fullscreen
// =============================================================================

bool DocumentPipHost::GetCanResize() {
  return true;
}

ui::mojom::WindowShowState DocumentPipHost::GetWindowShowState() const {
  if (!widget_) {
    return ui::mojom::WindowShowState::kDefault;
  }
  if (widget_->IsMinimized()) {
    return ui::mojom::WindowShowState::kMinimized;
  }
  if (widget_->IsMaximized()) {
    return ui::mojom::WindowShowState::kMaximized;
  }
  if (widget_->IsFullscreen()) {
    return ui::mojom::WindowShowState::kFullscreen;
  }
  return ui::mojom::WindowShowState::kNormal;
}

content::FullscreenState DocumentPipHost::GetFullscreenState(
    const content::WebContents* web_contents) const {
  // PiP windows are never fullscreen.
  return content::FullscreenState();
}

bool DocumentPipHost::IsFullscreenForTabOrPending(
    const content::WebContents* web_contents) {
  return false;
}

bool DocumentPipHost::CanEnterFullscreenModeForTab(
    content::RenderFrameHost* requesting_frame) {
  // PiP windows cannot enter fullscreen.
  return false;
}

// =============================================================================
// WebContentsDelegate - Feature Capabilities
// =============================================================================

bool DocumentPipHost::CanOverscrollContent() {
  return false;
}

bool DocumentPipHost::IsBackForwardCacheSupported(
    content::WebContents& web_contents) {
  return true;
}

bool DocumentPipHost::ShouldFocusLocationBarByDefault(
    content::WebContents* source) {
  return false;
}

bool DocumentPipHost::ShouldUseInstancedSystemMediaControls() const {
  return false;
}

content::WebContents* DocumentPipHost::GetResponsibleWebContents(
    content::WebContents* web_contents) {
  return web_contents;
}

std::string DocumentPipHost::GetTitleForMediaControls(
    content::WebContents* web_contents) {
  return std::string();
}

void DocumentPipHost::UpdatePreferredSize(content::WebContents* web_contents,
                                          const gfx::Size& pref_size) {
  // TODO(nicostap): Animate to preferred size once
  // DocumentPipBoundsController lands.
}

std::optional<gfx::Rect> DocumentPipHost::GetWindowBoundsInScreen() {
  if (widget_) {
    return widget_->GetWindowBoundsInScreen();
  }
  return std::nullopt;
}

void DocumentPipHost::BeforeUnloadFired(content::WebContents* tab,
                                        bool proceed,
                                        bool* proceed_to_fire_unload) {
  // PiP windows always proceed - no "are you sure?" interstitial.
  if (proceed_to_fire_unload) {
    *proceed_to_fire_unload = true;
  }
}

// =============================================================================
// WebContentsDelegate - Media
// =============================================================================

void DocumentPipHost::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Route camera/mic requests through the normal media-permission stack. The
  // child WebContents has its own PermissionRequestManager (created in
  // CreateAndShowPipWindow), so any prompt anchors to the PiP frame's location
  // icon rather than a Browser toolbar.
  const extensions::Extension* extension =
      GetExtensionForOrigin(GetProfile(), request.security_origin);
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), extension);
}

bool DocumentPipHost::CheckMediaAccessPermission(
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

// =============================================================================
// Private helpers
// =============================================================================

void DocumentPipHost::CreateChildWebContentsHelpers(
    content::WebContents* child_web_contents) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  extensions::ChromeExtensionWebContentsObserver::CreateForWebContents(
      child_web_contents);
  // Supply extension identity without registering the script-created document
  // with session restore. TabHelper preserves an existing SessionTabHelper.
  sessions::SessionTabHelper::CreateForWebContents(
      child_web_contents, sessions::SessionTabHelper::DelegateLookup());
  auto* session_helper =
      sessions::SessionTabHelper::FromWebContents(child_web_contents);
  extensions::ChromeExtensionWebContentsObserver::FromWebContents(
      child_web_contents)
      ->ListenToWindowIdChangesFrom(session_helper);
  session_helper->SetWindowID(session_id_);
  extensions::TabHelper::CreateForWebContents(child_web_contents);
  zoom::ZoomController::CreateForWebContents(child_web_contents);
#endif

  RecentlyAudibleHelper::CreateForWebContents(child_web_contents);

#if BUILDFLAG(IS_CHROMEOS)
  policy::DlpContentTabHelper::MaybeCreateForWebContents(child_web_contents);
#endif

  // Create PageSpecificContentSettings so media grants from the PiP document
  // are recorded on the child and mirrored onto the opener via the PiP
  // synced-settings path (MaybeGetSyncedSettingsForPictureInPicture). Without
  // it, PermissionBubbleMediaAccessHandler::UpdatePageSpecificContentSettings()
  // finds no instance for the child frame and drops the grant, so the opener's
  // content-setting icons (e.g. camera) never light up. Mirrors TabHelpers.
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      child_web_contents, std::make_unique<PageSpecificContentSettingsDelegate>(
                              child_web_contents));

  // Create the PermissionRequestManager so camera/mic prompts triggered from
  // the PiP document have a manager to drive them; the prompt anchors to the
  // PiP frame's location icon via the shared bubble-anchor path.
  permissions::PermissionRequestManager::CreateForWebContents(
      child_web_contents);

  // PageSpecificContentSettingsDelegate::UpdateLocationBar() expects the
  // permission recovery tracker to be available when camera/mic are accessed.
  permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
      child_web_contents);

  // Attach a JavaScript dialog manager so alert()/confirm()/prompt() dialogs
  // from the PiP document are shown window-modal to the PiP widget, using a
  // PiP-specific delegate that does not depend on Browser/TabStripModel.
  javascript_dialogs::TabModalDialogManager::CreateForWebContents(
      child_web_contents,
      std::make_unique<DocumentPipDialogManagerDelegate>(widget_.get()));

  // Create and wire WebContentsModalDialogManager so non-JavaScript web-modal
  // dialogs (FIDO/WebAuthn prompts, permissions, HTTP Basic Auth) function
  // properly.
  web_modal::WebContentsModalDialogManager::CreateForWebContents(
      child_web_contents);
  web_modal::WebContentsModalDialogManager::FromWebContents(child_web_contents)
      ->SetDelegate(this);
}

void DocumentPipHost::ClosePipWindow() {
  if (!widget_) {
    return;
  }

  PrepareForWidgetDestruction();

  // CLIENT_OWNS_WIDGET: synchronously destroy the widget. This tears down the
  // view tree -> DocumentPipContentsView (the WebView) -> child WebContents.
  // The widget references `widget_delegate_` by raw pointer, so destroy the
  // widget first, then the delegate.
  widget_.reset();
  widget_delegate_.reset();
}

void DocumentPipHost::PrepareForWidgetDestruction() {
  // An external native close prepares here before the synchronous close
  // callback releases ownership. Run the cleanup only once per window.
  if (!widget_observation_.IsObserving()) {
    return;
  }

  PictureInPictureWindowManager::GetInstance()->OnPictureInPictureWindowHidden(
      this);
  widget_observation_.Reset();
  contents_view_observation_.Reset();
#if BUILDFLAG(IS_WIN)
  // Stop forwarding capture-exclusion changes to the widget before it goes
  // away. The widget stays excluded, so it cannot flash into a capture while
  // it closes.
  pip_exclusion_observer_.reset();
#endif
  interactive_resize_in_progress_ = false;
  last_widget_bounds_.reset();
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Unpublish while both the Widget and child WebContents are still alive.
  window_controller_.reset();
  session_id_ = SessionID::InvalidValue();
#endif
  modal_dialog_host_observer_list_.Notify(
      &web_modal::ModalDialogHostObserver::OnHostDestroying);

  // Destroy the child-dialog observer before the widget it observes, so its
  // scoped observations remove themselves while the widget is still alive.
  child_dialog_observer_helper_.reset();

  // Clear the child's delegate before tearing down, since the host set itself
  // as delegate in CreateAndShowPipWindow(). This must happen before
  // OnTabClosing() below: exiting pointer lock there can synchronously call
  // back into WebContentsDelegate::LostPointerLock(), which (while we're
  // still the delegate) re-enters this host and can drive a bubble hide
  // callback that synchronously calls Close(). That reentrant ClosePipWindow()
  // would destroy widget_/child out from under this still-running function.
  // Clearing the delegate first makes that reentrant path a no-op.
  content::WebContents* child = GetChildWebContents();
  if (child) {
    if (auto* dialog_manager =
            web_modal::WebContentsModalDialogManager::FromWebContents(child)) {
      dialog_manager->SetDelegate(nullptr);
    }
    child->SetDelegate(nullptr);
  }
  // Take local ownership before calling OnTabClosing(), since a reentrant
  // ClosePipWindow() (see above) could otherwise reset
  // exclusive_access_context_ out from under this function while it's still in
  // use.
  std::unique_ptr<ExclusiveAccessContextImpl> exclusive_access_context =
      std::move(exclusive_access_context_);
  if (child && exclusive_access_context) {
    exclusive_access_context->GetExclusiveAccessManager()->OnTabClosing(child);
  }

#if !BUILDFLAG(IS_WIN)
  if (fade_animator_) {
    fade_animator_->CancelAndReset();
    fade_animator_.reset();
  }
#endif
  // Destroy the tucker before the widget, since it references the widget.
  tucker_.reset();
  is_tucking_forced_ = false;
}

void DocumentPipHost::OnWidgetCloseRequested(
    views::Widget::ClosedReason reason) {
  ClosePipWindow();
}

bool DocumentPipHost::IsChildResizePendingForTesting() const {
  return child_dialog_observer_helper_ &&
         child_dialog_observer_helper_
             ->IsChildResizePendingForTesting();  // IN-TEST
}

void DocumentPipHost::RunPendingChildResizeForTesting() {
  if (child_dialog_observer_helper_) {
    child_dialog_observer_helper_
        ->RunPendingChildResizeForTesting();  // IN-TEST
  }
}

// =============================================================================
// PictureInPictureWindow
// =============================================================================

void DocumentPipHost::SetForcedTucking(bool tuck) {
  if (!tucker_ && widget_) {
    tucker_ = std::make_unique<PictureInPictureTucker>(*widget_);
  }
  is_tucking_forced_ = tuck;

  // Attempting to tuck our Widget before it's been shown causes issues since
  // it may be still adjusting its bounds. Once visible, tucking will be
  // enforced.
  if (widget_ && widget_->IsVisible()) {
    if (is_tucking_forced_) {
      tucker_->Tuck();
    } else {
      tucker_->Untuck();
    }
  }
}

void DocumentPipHost::EnforceTucking() {
  if (!tucker_ || !widget_ || !widget_->IsVisible()) {
    return;
  }

  if (is_tucking_forced_) {
    tucker_->Tuck();
  } else {
    tucker_->Untuck();
  }
}

void DocumentPipHost::OnUserDesiredBoundsChanged(const gfx::Rect& bounds) {
  CHECK(widget_);
  const auto pip_display = display::Screen::Get()->GetDisplayNearestWindow(
      widget_->GetNativeWindow());
  PictureInPictureWindowManager::GetInstance()->UpdateCachedBounds(bounds,
                                                                   pip_display);
}

views::Widget* DocumentPipHost::GetPipWidget() {
  return GetWidget();
}

gfx::Size DocumentPipHost::ComputeDialogPadding() const {
  // The PiP widget removes the standard frame, so its native client area is
  // the whole window, including the frame view's top bar. Measure against the
  // maximum dialog size instead, matching PictureInPictureBrowserFrameView.
  if (!widget_ || !widget_delegate_) {
    return gfx::Size();
  }
  return widget_->GetWindowBoundsInScreen().size() - GetMaximumDialogSize();
}

void DocumentPipHost::PositionChildDialog(views::Widget* child_dialog) {
  if (!widget_ || !child_dialog->IsModal()) {
    return;
  }

  // The exit-instruction popup positions itself relative to the PiP window.
  if (child_dialog->GetContentsView()->GetProperty(
          views::kElementIdentifierKey) ==
      kExclusiveAccessBubbleViewElementId) {
    return;
  }

  if (child_dialog->GetWindowBoundsInScreen().IsEmpty()) {
    return;
  }
  if (child_dialog->widget_delegate()->GetModalType() ==
      ui::mojom::ModalType::kChild) {
    // The shared helper handles child-widget coordinates for web modals.
    constrained_window::UpdateWebContentsModalDialogPosition(child_dialog,
                                                             this);
    return;
  }

  gfx::Rect dialog_bounds = child_dialog->GetWindowBoundsInScreen();
  gfx::Point origin = GetDialogPosition(dialog_bounds.size());
  if (child_dialog->non_client_view() &&
      child_dialog->non_client_view()->frame_view()) {
    origin.set_y(
        origin.y() -
        child_dialog->non_client_view()->frame_view()->GetInsets().top());
  }
  views::View::ConvertPointToScreen(widget_->GetRootView(), &origin);
  dialog_bounds.set_origin(origin);
  child_dialog->SetBounds(dialog_bounds);
}

#if BUILDFLAG(IS_MAC)
void DocumentPipHost::OnAnyBrowserEnteredFullscreen() {
  if (widget_) {
    widget_->MoveToActiveFullscreenSpace();
  }
}
#endif

// =============================================================================
// web_modal::WebContentsModalDialogManagerDelegate
// =============================================================================

void DocumentPipHost::SetWebContentsBlocked(content::WebContents* web_contents,
                                            bool blocked) {
  CHECK_EQ(GetChildWebContents(), web_contents, base::NotFatalUntil::M162);
  // Dim the PiP contents while any web-modal dialog (JavaScript dialogs, HTTP
  // Basic Auth, WebAuthn, etc.) blocks interaction. This mirrors how
  // Browser-backed windows drive their scrim from the blocked state rather than
  // from individual dialog notifications.
  if (widget_delegate_) {
    if (auto* contents_view = widget_delegate_->GetDocumentPipContentsView()) {
      contents_view->SetDialogScrimVisible(blocked);
    }
  }
  if (!blocked && widget_ && widget_->IsActive()) {
    FocusChildWebContents();
  }
}

web_modal::WebContentsModalDialogHost*
DocumentPipHost::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  CHECK_EQ(GetChildWebContents(), web_contents, base::NotFatalUntil::M162);
  return this;
}

bool DocumentPipHost::IsWebContentsVisible(content::WebContents* web_contents) {
  CHECK_EQ(GetChildWebContents(), web_contents, base::NotFatalUntil::M162);
  return widget_ && !widget_->IsClosed() && widget_->IsVisible() &&
         !widget_->IsMinimized();
}

// =============================================================================
// web_modal::WebContentsModalDialogHost
// =============================================================================

gfx::NativeView DocumentPipHost::GetHostView() const {
  return widget_ ? widget_->GetNativeView() : gfx::NativeView();
}

gfx::Point DocumentPipHost::GetDialogPosition(const gfx::Size& size) {
  if (!widget_ || !widget_delegate_) {
    return gfx::Point();
  }
  auto* contents_view = widget_delegate_->GetDocumentPipContentsView();
  if (!contents_view) {
    return gfx::Point();
  }
  gfx::Rect contents_area =
      contents_view->ConvertRectToWidget(contents_view->GetLocalBounds());
  int middle_x = contents_area.x() + contents_area.width() / 2;
  int dialog_x = middle_x - size.width() / 2;
  int max_x = contents_area.right() - size.width();
  dialog_x = std::max(std::min(dialog_x, max_x), contents_area.x());
  return gfx::Point(dialog_x, contents_area.y() - kConstrainedWindowOverlap);
}

gfx::Size DocumentPipHost::GetMaximumDialogSize() {
  return std::as_const(*this).GetMaximumDialogSize();
}

gfx::Size DocumentPipHost::GetMaximumDialogSize() const {
  if (!widget_ || !widget_delegate_) {
    return gfx::Size();
  }
  if (auto* contents_view = widget_delegate_->GetDocumentPipContentsView()) {
    gfx::Size size = contents_view->size();
    size.Enlarge(0, kConstrainedWindowOverlap);
    return size;
  }
  return widget_->GetContentsView() ? widget_->GetContentsView()->size()
                                    : gfx::Size();
}

void DocumentPipHost::AddObserver(
    web_modal::ModalDialogHostObserver* observer) {
  modal_dialog_host_observer_list_.AddObserver(observer);
}

void DocumentPipHost::RemoveObserver(
    web_modal::ModalDialogHostObserver* observer) {
  modal_dialog_host_observer_list_.RemoveObserver(observer);
}

// =============================================================================
// views::WidgetObserver & views::ViewObserver
// =============================================================================

void DocumentPipHost::OnWidgetActivationChanged(views::Widget* widget,
                                                bool active) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (active && window_controller_) {
    window_controller_->NotifyWindowFocusChanged(/*has_focus=*/true);
  }
#endif
  if (!active || !restore_focus_on_activation_) {
    return;
  }

  restore_focus_on_activation_ = false;
  auto* manager = web_modal::WebContentsModalDialogManager::FromWebContents(
      GetChildWebContents());
  if (!manager || !manager->IsDialogActive()) {
    FocusChildWebContents();
  }
}

void DocumentPipHost::OnWidgetBoundsChanged(views::Widget* widget,
                                            const gfx::Rect& new_bounds) {
  TryNotifyWindowBoundsChanged(new_bounds);
  if (exclusive_access_context_) {
    exclusive_access_context_->RepositionBubble();
  }
  NotifyPositionRequiresUpdate();
}

void DocumentPipHost::OnWindowBeginUserBoundsChange() {
  if (!widget_ || !widget_observation_.IsObserving()) {
    return;
  }
  interactive_resize_in_progress_ = true;
}

void DocumentPipHost::OnWindowEndUserBoundsChange() {
  interactive_resize_in_progress_ = false;
  if (!widget_ || !widget_observation_.IsObserving()) {
    return;
  }
  TryNotifyWindowBoundsChanged(widget_->GetWindowBoundsInScreen());
}

void DocumentPipHost::OnWidgetVisibilityChanged(views::Widget* widget,
                                                bool visible) {
  if (visible) {
    EnforceTucking();
  }
}

void DocumentPipHost::OnWidgetDestroying(views::Widget* widget) {
  // Views still uses the client view after this notification. The
  // MakeCloseSynchronous callback releases the widget after native destruction.
  PrepareForWidgetDestruction();
}

void DocumentPipHost::OnViewBoundsChanged(views::View* observed_view) {
  NotifyPositionRequiresUpdate();
}

void DocumentPipHost::OnViewIsDeleting(views::View* observed_view) {
  contents_view_observation_.Reset();
}

void DocumentPipHost::FocusChildWebContents() {
  if (!widget_delegate_) {
    return;
  }

  if (auto* contents_view = widget_delegate_->GetDocumentPipContentsView()) {
    contents_view->RequestFocus();
  }
  if (auto* child_web_contents = GetChildWebContents()) {
    child_web_contents->Focus();
  }
}

void DocumentPipHost::NotifyPositionRequiresUpdate() {
  modal_dialog_host_observer_list_.Notify(
      &web_modal::ModalDialogHostObserver::OnPositionRequiresUpdate);
}

void DocumentPipHost::TryNotifyWindowBoundsChanged(
    const gfx::Rect& widget_bounds) {
  if (interactive_resize_in_progress_ || last_widget_bounds_ == widget_bounds) {
    return;
  }

  last_widget_bounds_ = widget_bounds;

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (window_controller_) {
    window_controller_->NotifyWindowBoundsChanged();
  }
#endif
}
