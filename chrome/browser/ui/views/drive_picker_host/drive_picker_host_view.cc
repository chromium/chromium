// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/drive_picker_host/drive_picker_host_view.h"

#include <algorithm>
#include <memory>

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_result_handler.mojom.h"
#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/buildflags.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
#include "ui/aura/window.h"
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#endif

namespace {

gfx::Rect GetReferenceBounds(const views::Widget* widget) {
  if (!widget) {
    return gfx::Rect();
  }
  return widget->parent() ? widget->parent()->GetWindowBoundsInScreen()
                          : widget->GetWindowBoundsInScreen();
}

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
bool IsDesktopAuraWidget(const views::Widget* widget) {
  if (!widget) {
    return false;
  }
  aura::Window* window = widget->GetNativeWindow();
  return window && window->GetRootWindow() &&
         views::DesktopNativeWidgetAura::ForWindow(window->GetRootWindow()) ==
             widget->native_widget_private();
}
#endif

}  // namespace

DrivePickerHostView::DrivePickerHostView(
    Profile* profile,
    BrowserWindowInterface* browser_window_interface,
    drive_picker_host::DrivePickerHostRequest::RequestType initial_ui_type,
    Style style)
    : browser_window_interface_(browser_window_interface),
      current_ui_type_(initial_ui_type),
      style_(style) {
  // Set the view to paint to a layer so that the view can be transparent over
  // the web contents. This allows the web contents to appear like a floating
  // dialog over the browser window.
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  SetBackground(nullptr);
  SetBorder(nullptr);
  SetLayoutManager(std::make_unique<views::FillLayout>());
  views::WebView* web_view =
      AddChildView(std::make_unique<views::WebView>(profile));
  view_tracker_.SetView(web_view);
  web_view->SetBackground(nullptr);

  // Since the `WebView` was just created with a valid profile,
  // `GetWebContents()` is guaranteed to return a valid pointer. We use a
  // `CHECK` here to assert this state and remove redundant defensive checks.
  CHECK(web_view->GetWebContents());

  // Apply Chrome's renderer preferences (focus ring color, fonts, etc.) to the
  // hosted `WebContents`. Without this, Blink falls back to its built-in
  // default focus ring color (orange), which shows up around the Drive Picker
  // while it loads and takes focus.
  PrefsTabHelper::CreateForWebContents(web_view->GetWebContents());

  web_view->GetWebContents()->SetDelegate(this);
  SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
  SetOnEscCloseWidget();

  web_view->GetWebContents()->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  web_view->LoadInitialURL(GURL(chrome::kChromeUIDrivePickerHostURL));

  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
}

DrivePickerHostView::~DrivePickerHostView() {
  content::WebContents* contents = GetWebContents();
  if (contents && contents->GetWebUI()) {
    auto* drive_picker_host_ui =
        contents->GetWebUI()->GetController()->GetAs<DrivePickerHostUI>();
    if (drive_picker_host_ui) {
      drive_picker_host_ui->set_delegate(nullptr);
    }
  }
}

content::WebContents* DrivePickerHostView::GetWebContents() {
  if (!view_tracker_.view()) {
    return nullptr;
  }
  return views::AsViewClass<views::WebView>(view_tracker_.view())
      ->GetWebContents();
}

gfx::Size DrivePickerHostView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  if (current_ui_type_ ==
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog) {
    return GetClampedConsentDialogSize();
  }
  if (current_ui_type_ ==
      drive_picker_host::DrivePickerHostRequest::RequestType::kErrorDialog) {
    return kErrorDialogSize;
  }
  return style_ == Style::kGlic ? kGlicPickerDialogSize : kPickerDialogSize;
}

gfx::Size DrivePickerHostView::GetClampedConsentDialogSize() const {
  gfx::Size size = kConsentDialogSize;
  const display::Screen* screen = display::Screen::Get();
  if (!screen) {
    return size;
  }

  // Leave vertical breathing room so the consent dialog never clips against
  // the display work area or a shorter parent browser window.
  constexpr int kVerticalMargin = 48;
  int max_width = size.width();
  int max_height = size.height();

  const views::Widget* widget = GetWidget();
  const gfx::Rect reference_bounds = GetReferenceBounds(widget);
  const gfx::Rect work_area =
      !reference_bounds.IsEmpty()
          ? screen->GetDisplayMatching(reference_bounds).work_area()
          : screen->GetPrimaryDisplay().work_area();
  if (!work_area.IsEmpty()) {
    max_width = std::min(max_width, work_area.width());
    max_height = std::min(max_height, work_area.height() > kVerticalMargin
                                          ? work_area.height() - kVerticalMargin
                                          : work_area.height());
  }

  // Only clamp to the browser window when this dialog is parented to that
  // browser's modal dialog host (avoid clamping to smaller standalone anchors
  // such as the Omnibox Everywhere popup or Glic floaty).
  if (widget && widget->parent() && browser_window_interface_) {
    web_modal::WebContentsModalDialogHost* dialog_host =
        browser_window_interface_->GetWebContentsModalDialogHostForWindow();
    if (dialog_host && views::Widget::GetWidgetForNativeView(
                           dialog_host->GetHostView()) == widget->parent()) {
#if BUILDFLAG(IS_MAC)
      // On macOS, window-modal sheets attach below the browser toolbar and
      // AppKit does not shrink them to fit inside the browser window.
      constexpr int kSheetBottomMargin = 24;
      const int max_dialog_height =
          dialog_host->GetMaximumDialogSize().height();
      if (max_dialog_height > 0) {
        max_height =
            std::min(max_height, max_dialog_height > kSheetBottomMargin
                                     ? max_dialog_height - kSheetBottomMargin
                                     : max_dialog_height);
      }
#else
      bool is_top_level_desktop_widget = false;
#if BUILDFLAG(ENABLE_DESKTOP_AURA)
      is_top_level_desktop_widget = IsDesktopAuraWidget(widget);
#endif
      if (!is_top_level_desktop_widget) {
        const gfx::Rect parent_bounds =
            widget->parent()->GetWindowBoundsInScreen();
        if (!parent_bounds.IsEmpty()) {
          max_height = std::min(max_height,
                                parent_bounds.height() > kVerticalMargin
                                    ? parent_bounds.height() - kVerticalMargin
                                    : parent_bounds.height());
        }
      }
#endif
    }
  }

  size.SetToMin(gfx::Size(max_width, max_height));
  return size;
}

void DrivePickerHostView::OnTransitionToPicker() {
  current_ui_type_ =
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi;
  PreferredSizeChanged();
  CenterInWidget();
}

void DrivePickerHostView::OnTransitionToError() {
  current_ui_type_ =
      drive_picker_host::DrivePickerHostRequest::RequestType::kErrorDialog;
  PreferredSizeChanged();
  CenterInWidget();
}

void DrivePickerHostView::OnTransitionToConsent() {
  if (current_ui_type_ !=
      drive_picker_host::DrivePickerHostRequest::RequestType::kErrorDialog) {
    return;
  }
  current_ui_type_ =
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog;
  PreferredSizeChanged();
  CenterInWidget();
}

// static
void DrivePickerHostView::CenterPickerWidget(views::Widget* widget,
                                             const gfx::Size& size) {
  if (!widget) {
    return;
  }
#if BUILDFLAG(ENABLE_DESKTOP_AURA)
  // On Desktop Aura (Windows and Linux), when `widget` is a top-level
  // `DesktopNativeWidgetAura` (e.g. a Glic picker anchored to the smaller
  // detached floaty, or any `TYPE_WINDOW_FRAMELESS` dialog on Windows),
  // `HWNDMessageHandler::CenterWindow()` aligns a wider dialog's left edge
  // with its owner instead of centering and skips monitor clamping whenever an
  // owner `HWND` exists. Center over the parent widget (if any) and clamp to
  // the parent's display work area.
  if (IsDesktopAuraWidget(widget)) {
    const gfx::Rect reference_bounds = GetReferenceBounds(widget);
    const gfx::Rect work_area = display::Screen::Get()
                                    ->GetDisplayMatching(reference_bounds)
                                    .work_area();
    const gfx::Point center = !reference_bounds.IsEmpty()
                                  ? reference_bounds.CenterPoint()
                                  : work_area.CenterPoint();
    gfx::Rect bounds(center.x() - size.width() / 2,
                     center.y() - size.height() / 2, size.width(),
                     size.height());
    if (!work_area.IsEmpty()) {
      bounds.AdjustToFit(work_area);
    }
    widget->SetBoundsConstrained(bounds);
    return;
  }
#endif
  widget->CenterWindow(size);
}

void DrivePickerHostView::CenterInWidget() {
  CenterPickerWidget(GetWidget(), GetPreferredSize());
}

void DrivePickerHostView::RequestFocus() {
  views::WebView* web_view =
      views::AsViewClass<views::WebView>(view_tracker_.view());
  if (web_view) {
    web_view->RequestFocus();
    if (web_view->GetWebContents()) {
      web_view->GetWebContents()->Focus();
    }
  }
}

void DrivePickerHostView::AddedToWidget() {
  views::View::AddedToWidget();
  views::WebView* web_view =
      views::AsViewClass<views::WebView>(view_tracker_.view());
  if (web_view) {
#if BUILDFLAG(IS_MAC)
    // On Mac, `ModalType::kWindow` dialogs are presented as native AppKit
    // sheets (`IsWindowModalSheet()`), which force an opaque `NSWindow`
    // background and apply AppKit's own sheet corner radius
    // (crbug.com/40144839). Leave the view unclipped so OnePick's surface fills
    // the native sheet corner-to-corner without exposing the white `NSWindow`.
    const gfx::RoundedCornersF radii(0);
#else
    const gfx::RoundedCornersF radii(style_ == Style::kGlic ? kGlicCornerRadius
                                                            : 0);
#endif
    web_view->holder()->SetNativeViewCornerRadii(radii);
    layer()->SetRoundedCornerRadius(radii);
  }
}

bool DrivePickerHostView::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  if (accelerator.key_code() == ui::VKEY_ESCAPE) {
    views::Widget* widget = GetWidget();
    if (widget) {
      widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    }
    return true;
  }
  return false;
}

void DrivePickerHostView::TriggerDrivePickerHostUi(
    std::unique_ptr<drive_picker_host::DrivePickerHostRequest> request) {
  current_ui_type_ = request->type();
  PreferredSizeChanged();
  CenterInWidget();

  if (!view_tracker_.view()) {
    mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
        handler = request->TakeResultHandler();
    if (handler) {
      SendErrorToRequest(
          std::move(request),
          drive_picker_host::mojom::DrivePickerError::kViewNotFound);
    }
    return;
  }
  views::WebView* web_view =
      views::AsViewClass<views::WebView>(view_tracker_.view());
  if (!web_view) {
    mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
        handler = request->TakeResultHandler();
    if (handler) {
      SendErrorToRequest(
          std::move(request),
          drive_picker_host::mojom::DrivePickerError::kViewNotFound);
    }
    return;
  }
  content::WebContents* contents = web_view->GetWebContents();
  if (contents && contents->GetWebUI()) {
    auto* drive_picker_host_ui =
        contents->GetWebUI()->GetController()->GetAs<DrivePickerHostUI>();
    if (drive_picker_host_ui) {
      drive_picker_host_ui->set_delegate(this);
      drive_picker_host_ui->TriggerDrivePickerHost(std::move(request));
      return;
    }
  }

  mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
      handler = request->TakeResultHandler();
  if (handler) {
    SendErrorToRequest(
        std::move(request),
        drive_picker_host::mojom::DrivePickerError::kWebUINotFound);
  }
}

void DrivePickerHostView::SendErrorToRequest(
    std::unique_ptr<drive_picker_host::DrivePickerHostRequest> request,
    drive_picker_host::mojom::DrivePickerError error) {
  if (request && request->has_result_handler()) {
    mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler>(
        request->TakeResultHandler())
        ->OnError(error);
  }
}

content::WebContents* DrivePickerHostView::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (!browser_window_interface_) {
    return nullptr;
  }
  if (!params.url.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }
  content::OpenURLParams new_params(params);
  if (new_params.disposition == ui::mojom::WindowOpenDisposition::kCurrentTab ||
      new_params.disposition ==
          ui::mojom::WindowOpenDisposition::kNewForegroundTab) {
    new_params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  }
  return browser_window_interface_->OpenURL(
      new_params, std::move(navigation_handle_callback));
}

content::WebContents* DrivePickerHostView::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  if (!browser_window_interface_) {
    if (was_blocked) {
      *was_blocked = true;
    }
    return nullptr;
  }
  if (!target_url.SchemeIsHTTPOrHTTPS()) {
    if (was_blocked) {
      *was_blocked = true;
    }
    return nullptr;
  }
  ui::mojom::WindowOpenDisposition new_disposition = disposition;
  if (new_disposition == ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
      new_disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    new_disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  }
  chrome::AddWebContents(browser_window_interface_, source,
                         std::move(new_contents), target_url, new_disposition,
                         window_features);
  return nullptr;
}

BEGIN_METADATA(DrivePickerHostView)
END_METADATA
