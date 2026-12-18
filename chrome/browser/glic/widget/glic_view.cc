// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_view.h"

#include <algorithm>

#include "base/command_line.h"
#include "base/metrics/user_metrics.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/host/glic_drag_and_drop_util.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/widget/web_contents_delegate_util.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "printing/buildflags/buildflags.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/color/color_variant.h"
#include "ui/events/event_observer.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/draggable_region.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/views/background.h"
#include "ui/views/event_monitor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/content_accelerators/accelerator_util.h"
#endif  // BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)

namespace glic {

GlicView::GlicView(Profile* profile,
                   const gfx::Size& initial_size,
                   base::WeakPtr<ui::AcceleratorTarget> accelerator_delegate)
    : accelerator_delegate_(accelerator_delegate) {
  SetProperty(views::kElementIdentifierKey, kGlicViewElementId);
  SetLayoutManager(std::make_unique<views::FillLayout>());
  SetSize(initial_size);
  UpdateBackgroundColor();
  SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
}

GlicView::~GlicView() {
  loading_placeholder_controller_.ResetCapturer();
  DisableAutoResize();
  if (SetWebContentsDelegate(web_contents(), /*delegate=*/nullptr,
                             /*expected_delegate=*/this)) {
    RestoreProfileColorProviderSource(web_contents());
  }
}

bool GlicView::HandleKeyboardEvent(content::WebContents* source,
                                   const input::NativeWebKeyboardEvent& event) {
#if BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)
  // When Print Preview (or another WebContents-modal dialog) is open on Glic,
  // focus leaves `GlicView` so `PanelFocusDependentHotkeyManager` does not run.
  // Modal dialogs forward unhandled shortcuts through `HandleKeyboardEvent`;
  // consume only the print shortcut (and its paired kChar event) here so
  // Ctrl+P / Cmd+P presses do not fall through to `BrowserView` or the platform
  // menu and print the active tab, while still allowing keys like Esc to close
  // the dialog.
  if (event.GetType() == blink::WebInputEvent::Type::kChar &&
      ignore_next_char_event_) {
    ignore_next_char_event_ = false;
    return true;
  }
  ignore_next_char_event_ = false;

  if (source && (event.GetType() == blink::WebInputEvent::Type::kRawKeyDown ||
                 event.GetType() == blink::WebInputEvent::Type::kKeyDown)) {
    if (const auto* manager =
            web_modal::WebContentsModalDialogManager::FromWebContents(
                source->GetResponsibleWebContents());
        manager && manager->IsDialogActive() &&
        std::ranges::contains(
            LocalHotkeyManager::GetStaticAccelerators(
                LocalHotkeyManager::Command::kPrint),
            ui::GetAcceleratorFromNativeWebKeyboardEvent(event))) {
      ignore_next_char_event_ = true;
      return true;
    }
  }
#endif  // BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)
  return WebView::HandleKeyboardEvent(source, event);
}

void GlicView::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), nullptr);
}

bool GlicView::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

void GlicView::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   params);
}

bool GlicView::CanDragEnter(content::WebContents* source,
                            const content::DropData& data,
                            blink::DragOperationsMask operations_allowed) {
  // File upload is unavailable until the user completes the FRE; mirror the
  // disabled "+" upload menu by rejecting drags too.
  if (web_contents() &&
      !GlicEnabling::HasConsentedForProfile(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext()))) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(features::kGlicDragAndDropFileUpload)) {
    return false;
  }
  return IsValidDragPayload(data);
}

void GlicView::ContentsZoomChange(bool zoom_in) {
  if (zoom_changed_callback_) {
    zoom_changed_callback_.Run(zoom_in);
  }
}

void GlicView::EnableAutoResize(const gfx::Size& min_size,
                                const gfx::Size& max_size) {
  gfx::Size clamped_min_size(std::max(1, min_size.width()),
                             std::max(1, min_size.height()));
  gfx::Size clamped_max_size(
      std::max(clamped_min_size.width(), max_size.width()),
      std::max(clamped_min_size.height(), max_size.height()));
  if (auto_resize_enabled_ && auto_resize_min_size_ == clamped_min_size &&
      auto_resize_max_size_ == clamped_max_size) {
    return;
  }
  auto_resize_enabled_ = true;
  auto_resize_min_size_ = clamped_min_size;
  auto_resize_max_size_ = clamped_max_size;
  last_auto_resize_size_.reset();
  ApplyAutoResizeToRenderWidgetHostView();
}

void GlicView::DisableAutoResize() {
  if (!auto_resize_enabled_) {
    return;
  }
  auto_resize_enabled_ = false;
  last_auto_resize_size_.reset();
  DisableAutoResizeOnRenderWidgetHostView(web_contents());
}

void GlicView::SetWebContents(content::WebContents* new_web_contents) {
  loading_placeholder_controller_.ResetCapturer();
  content::WebContents* old_web_contents = web_contents();
  if (old_web_contents != new_web_contents &&
      IsAutoResizeActiveForWebContents()) {
    DisableAutoResizeOnRenderWidgetHostView(old_web_contents);
    last_auto_resize_size_.reset();
  }
  // Clear the delegate on the old WebContents if this view is currently the
  // delegate. Passing `/*expected_delegate=*/this` avoids clearing the delegate
  // if another view has already taken over (e.g. during transitions between
  // panel and floaty).
  const bool detached_old = SetWebContentsDelegate(
      old_web_contents, /*delegate=*/nullptr, /*expected_delegate=*/this);
  // Attach this view as the delegate for the new WebContents and disable
  // auto-resize before `views::WebView::SetWebContents()` attaches the native
  // view (which can trigger `OnBoundsChanged()` -> `rwhv->SetSize()`).
  SetWebContentsDelegate(new_web_contents, /*delegate=*/this);
  if (!auto_resize_enabled_) {
    DisableAutoResizeOnRenderWidgetHostView(new_web_contents);
  }
  views::WebView::SetWebContents(new_web_contents);
  if (detached_old && old_web_contents != new_web_contents) {
    RestoreProfileColorProviderSource(old_web_contents);
  }

  UpdateWebContentsSize();
  loading_placeholder_controller_.OnWebContentsAttached(new_web_contents);
}

void GlicView::RequestFocus() {
  if (loading_placeholder_controller_.MaybeRequestFocus()) {
    return;
  }
  views::WebView::RequestFocus();
}

views::View::FocusBehavior GlicView::GetFocusBehavior() const {
  if (loading_placeholder_controller_.is_showing()) {
    return FocusBehavior::NEVER;
  }
  return views::WebView::GetFocusBehavior();
}

void GlicView::RenderFrameCreated(content::RenderFrameHost* render_frame_host) {
  views::WebView::RenderFrameCreated(render_frame_host);
  loading_placeholder_controller_.SyncFocusAccessibilityState();
  if (web_contents() &&
      render_frame_host == web_contents()->GetPrimaryMainFrame()) {
    if (!auto_resize_enabled_) {
      DisableAutoResizeOnRenderWidgetHostView(web_contents());
    }
    UpdateWebContentsSize();
  }
}

void GlicView::RenderFrameHostChanged(content::RenderFrameHost* old_host,
                                      content::RenderFrameHost* new_host) {
  views::WebView::RenderFrameHostChanged(old_host, new_host);
  loading_placeholder_controller_.SyncFocusAccessibilityState();
  if (web_contents() && new_host == web_contents()->GetPrimaryMainFrame()) {
    if (!auto_resize_enabled_) {
      DisableAutoResizeOnRenderWidgetHostView(web_contents());
    }
    UpdateWebContentsSize();
  }
}

void GlicView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  views::WebView::OnBoundsChanged(previous_bounds);
  loading_placeholder_controller_.UpdateBounds();
  if (!IsAutoResizeActiveForWebContents()) {
    UpdateWebContentsSize();
  }
  if (size_changed_callback_ && previous_bounds.size() != size()) {
    size_changed_callback_.Run();
  }
}

void GlicView::UpdateWebContentsSize() {
  if (IsAutoResizeActiveForWebContents()) {
    ApplyAutoResizeToRenderWidgetHostView();
    return;
  }
  const gfx::Size contents_size = GetContentsBounds().size();
  if (!web_contents() || contents_size.IsEmpty()) {
    return;
  }
  if (auto* rwhv = web_contents()->GetRenderWidgetHostView()) {
    rwhv->SetSize(contents_size);
  }
  InvalidateLayout();
}

bool GlicView::IsAutoResizeActiveForWebContents() const {
  return auto_resize_enabled_ && web_contents() &&
         pwc::PrivilegedWebContents::FromWebContents(web_contents()) != nullptr;
}

void GlicView::ApplyAutoResizeToRenderWidgetHostView() {
  if (!IsAutoResizeActiveForWebContents() ||
      web_contents()->IsBeingDestroyed()) {
    return;
  }
  auto* pwc = pwc::PrivilegedWebContents::FromWebContents(web_contents());
  if (!pwc || pwc->embedder_delegate() != this) {
    return;
  }
  if (auto* rwhv = web_contents()->GetRenderWidgetHostView()) {
    rwhv->EnableAutoResize(auto_resize_min_size_, auto_resize_max_size_);
  }
}

void GlicView::DisableAutoResizeOnRenderWidgetHostView(
    content::WebContents* target_web_contents) {
  if (!target_web_contents || target_web_contents->IsBeingDestroyed()) {
    return;
  }
  if (auto* pwc =
          pwc::PrivilegedWebContents::FromWebContents(target_web_contents);
      pwc && pwc->embedder_delegate() == this) {
    if (auto* rwhv = target_web_contents->GetRenderWidgetHostView()) {
      rwhv->DisableAutoResize(GetContentsBounds().size());
    }
  }
}

void GlicView::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    content::WebContents* contents) {
  draggable_region_ = gfx::DraggableRegionsToSkRegion(regions);
}

void GlicView::ResizeDueToAutoResize(content::WebContents* source,
                                     const gfx::Size& new_size) {
  if (!auto_resize_callback_ || source != web_contents() ||
      !IsAutoResizeActiveForWebContents() || new_size.IsEmpty()) {
    return;
  }

  gfx::Size clamped_size = new_size;
  clamped_size.SetToMax(auto_resize_min_size_);
  clamped_size.SetToMin(auto_resize_max_size_);

  if (last_auto_resize_size_ == clamped_size) {
    return;
  }

  last_auto_resize_size_ = clamped_size;
  auto_resize_callback_.Run(clamped_size);
}

bool GlicView::HandleWindowCreation(
    content::RenderFrameHost* opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  return MaybeHandleGlicWindowCreation(opener, target_url, disposition,
                                       features, user_gesture,
                                       initiator_origin);
}

bool GlicView::IsPointWithinDraggableRegion(const gfx::Point& point) {
  if (loading_placeholder_controller_.is_showing()) {
    return loading_placeholder_controller_.IsPointWithinDraggableRegion(point);
  }
  return draggable_region_.contains(point.x(), point.y());
}

void GlicView::UpdateBackgroundColor() {
  SetBackground(views::CreateLayerBasedRoundedBackground(kColorGlicBackground,
                                                         background_radii_));
  background()->SetInternalName("GlicView/background");
  SetClipLayerToVisibleBounds(true);

  if (views::Widget* widget = GetWidget();
      widget &&
      base::FeatureList::IsEnabled(features::kGlicExplicitBackgroundColor)) {
    // Set the native widget background color if needed.
    widget->SetBackgroundColor(kColorGlicBackground);
  }
}

void GlicView::OnThemeChanged() {
  views::WebView::OnThemeChanged();
  UpdateBackgroundColor();
}

void GlicView::SetBackgroundRoundedCorners(const gfx::RoundedCornersF& radii) {
  if (radii == background_radii_) {
    return;
  }

  background_radii_ = radii;
  loading_placeholder_controller_.SetBackgroundRoundedCorners(radii);
  UpdateBackgroundColor();
}

void GlicView::ConfigureLoadingPlaceholder(
    GlicLoadingPlaceholderView::Mode mode,
    base::RepeatingClosure close_callback,
    base::RepeatingClosure interaction_callback) {
  loading_placeholder_controller_.Configure(mode, std::move(close_callback),
                                            std::move(interaction_callback));
}

void GlicView::SetShowingLoadingPlaceholder(bool showing) {
  loading_placeholder_controller_.SetShowing(showing);
}

bool GlicView::IsShowingLoadingPlaceholder() const {
  return loading_placeholder_controller_.is_showing();
}

bool GlicView::HasFocusInHierarchy() const {
  const views::FocusManager* focus_manager = GetFocusManager();
  const views::View* focused_view =
      focus_manager ? focus_manager->GetFocusedView() : nullptr;
  return focused_view && Contains(focused_view);
}

GlicLoadingPlaceholderView* GlicView::loading_placeholder_view_for_testing() {
  return loading_placeholder_controller_.placeholder_view();
}

bool GlicView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator_delegate_) {
    return accelerator_delegate_->AcceleratorPressed(accelerator);
  }

  return false;
}

BEGIN_METADATA(GlicView)
END_METADATA

}  // namespace glic
