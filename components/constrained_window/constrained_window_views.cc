// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/constrained_window_views.h"

#include <algorithm>
#include <memory>

#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/constrained_window/constrained_window_views_client.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/widget/native_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using web_modal::ModalDialogHost;
using web_modal::ModalDialogHostObserver;

DEFINE_UI_CLASS_PROPERTY_TYPE(ModalDialogHostObserver*)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(ModalDialogHostObserver,
                                   kModalDialogHostObserverKey)

namespace constrained_window {

const void* kConstrainedWindowWidgetIdentifier = "ConstrainedWindowWidget";

namespace {

// Storage access for the currently active ConstrainedWindowViewsClient.
std::unique_ptr<ConstrainedWindowViewsClient>& CurrentBrowserModalClient() {
  static base::NoDestructor<std::unique_ptr<ConstrainedWindowViewsClient>>
      client;
  return *client;
}

// True if `widget` is a child-modal dialog hosted in its own top-level widget,
// so it isn't clipped to the host window.
bool IsUnclippedChildModal(views::Widget* widget) {
  return widget->is_top_level() && widget->widget_delegate() &&
         widget->widget_delegate()->force_top_level_for_child_modal();
}

// Closes the dialog widget when the modal host has been destroyed and applies
// positioning changes from the ModalDialogHost to the Widget.
class ModalDialogHostObserverViews : public ModalDialogHostObserver {
 public:
  ModalDialogHostObserverViews(ModalDialogHost* host,
                               views::Widget* dialog_widget,
                               bool auto_update_position)
      : host_(host),
        dialog_widget_(dialog_widget),
        auto_update_position_(auto_update_position) {
    CHECK(host_);
    CHECK(dialog_widget_);
    modal_dialog_host_observation_.Observe(host);
  }
  ModalDialogHostObserverViews(const ModalDialogHostObserverViews&) = delete;
  ModalDialogHostObserverViews& operator=(const ModalDialogHostObserverViews&) =
      delete;
  ~ModalDialogHostObserverViews() override = default;

  // ModalDialogHostObserver:
  void OnPositionRequiresUpdate() override {
    if (auto_update_position_) {
      CHECK(host_);
      UpdateWidgetModalDialogPosition(dialog_widget_, host_);
    }
  }
  void OnHostDestroying() override {
    // Synchronously close the dialog widget to avoid dangling references to the
    // host.
    modal_dialog_host_observation_.Reset();
    host_ = nullptr;
    dialog_widget_->CloseNow();
  }

 private:
  // The modal host for the widget that owns this observer.
  raw_ptr<ModalDialogHost> host_;

  // Owns this observer.
  raw_ptr<views::Widget> dialog_widget_;

  // Applies positioning changes from the ModalDialogHost to the Widget if true.
  const bool auto_update_position_;

  base::ScopedObservation<ModalDialogHost, ModalDialogHostObserver>
      modal_dialog_host_observation_{this};
};

gfx::Rect GetModalDialogBounds(views::Widget* widget,
                               web_modal::ModalDialogHost* dialog_host,
                               const gfx::Size& size) {
  views::Widget* const host_widget =
      views::Widget::GetWidgetForNativeView(dialog_host->GetHostView());
  if (!host_widget) {
    return gfx::Rect();
  }

  gfx::Point position = dialog_host->GetDialogPosition(size);
  // Align the first row of pixels inside the border. This is the apparent top
  // of the dialog.
  position.set_y(position.y() -
                 widget->non_client_view()->frame_view()->GetInsets().top());

  gfx::Rect dialog_bounds(position, size);

  if (widget->is_top_level()) {
    // The host may cap `size` below the dialog's minimum size (e.g. a narrow
    // Document Picture-in-Picture window). Some platforms grow a top-level
    // window back to its minimum size without moving it, which can push it
    // off the display, so position it using the size it will really have.
    const gfx::Size minimum_size = widget->GetMinimumSize();
    gfx::Size fitted_size = dialog_bounds.size();
    fitted_size.SetToMax(minimum_size);
    const bool grown_to_minimum_size = fitted_size != dialog_bounds.size();
    dialog_bounds.set_size(fitted_size);

    // DesktopScreenPositionClient::SetBounds() subtracts the host root window
    // origin for top-level embedded widgets, and Wayland child surface
    // positioning translates bounds relative to the parent window origin.
    // Always offset by the host's screen origin even when global screen
    // coordinates are not supported.
    gfx::Rect dialog_screen_bounds =
        dialog_bounds +
        host_widget->GetClientAreaBoundsInScreen().OffsetFromOrigin();
    if (IsUnclippedChildModal(widget)) {
      // Keep the dialog within the display work area rather than the host
      // window. Rather than moving it up over the host's toolbar, shrink it so
      // that its bottom stays on screen, but not below its minimum height.
      // Without global screen coordinates (Wayland), this is only accurate
      // where the host's assumed origin matches its real one (e.g. when
      // maximized).
      const gfx::Rect work_area =
          display::Screen::Get()
              ->GetDisplayNearestView(dialog_host->GetHostView())
              .work_area();
      dialog_screen_bounds.set_width(
          std::min(dialog_screen_bounds.width(), work_area.width()));
      dialog_screen_bounds.set_height(std::clamp(
          work_area.bottom() - dialog_screen_bounds.y(),
          std::min(minimum_size.height(), work_area.height()),
          std::min(dialog_screen_bounds.height(), work_area.height())));
      if (SupportsGlobalScreenCoordinates()) {
        dialog_screen_bounds.AdjustToFit(work_area);
      }
      return dialog_screen_bounds;
    }
    if (SupportsGlobalScreenCoordinates()) {
      const gfx::Rect host_screen_bounds =
          host_widget->GetWindowBoundsInScreen();

      // TODO(crbug.com/40851111): The requested dialog bounds should never fall
      // outside the bounds of the transient parent.
      DCHECK(dialog_screen_bounds.Intersects(host_screen_bounds));

      // Adjust the dialog bound to ensure it remains visible on the display.
      const gfx::Rect display_work_area =
          display::Screen::Get()
              ->GetDisplayNearestView(dialog_host->GetHostView())
              .work_area();
      if (!display_work_area.Contains(dialog_screen_bounds)) {
        dialog_screen_bounds.AdjustToFit(display_work_area);
      }

      // For platforms that clip transient children to the viewport, maximize
      // the bounds on the display whilst keeping them within the host bounds
      // to avoid viewport clipping.
      // In the case that the host window bounds do not have sufficient overlap
      // with the display, and the dialog cannot be shown in its entirety, this
      // is a recoverable state as users are still able to reposition the host
      // window back onto the display.
      // Skip this if the dialog had to grow past the host's maximum dialog
      // size, since snapping it to the host would move it back off the
      // display without avoiding any clipping.
      const bool fits_in_host =
          host_screen_bounds.width() >= dialog_screen_bounds.width() &&
          host_screen_bounds.height() >= dialog_screen_bounds.height();
      if (PlatformClipsChildrenToViewport() &&
          !host_screen_bounds.Contains(dialog_screen_bounds) &&
          (fits_in_host || !grown_to_minimum_size)) {
        dialog_screen_bounds.AdjustToFit(host_screen_bounds);
      }
    }

    // Readjust the position of the dialog.
    dialog_bounds.set_origin(dialog_screen_bounds.origin());
  }
  return dialog_bounds;
}

void UpdateModalDialogPosition(views::Widget* widget,
                               web_modal::ModalDialogHost* dialog_host,
                               const gfx::Size& size) {
  // Do not forcibly update the dialog widget position if it is being dragged.
  if (widget->HasCapture()) {
    return;
  }

  views::Widget* const host_widget =
      views::Widget::GetWidgetForNativeView(dialog_host->GetHostView());

  // If the host view is not backed by a Views::Widget, just update the widget
  // size. This can happen on MacViews under the Cocoa browser where the window
  // modal dialogs are displayed as sheets, and their position is managed by a
  // ConstrainedWindowSheetController instance.
  if (!host_widget) {
    widget->SetSize(size);
    return;
  }

  widget->SetBounds(GetModalDialogBounds(widget, dialog_host, size));
}

void ConfigureDesiredBoundsDelegate(views::WidgetDelegate* dialog_delegate,
                                    web_modal::ModalDialogHost* dialog_host) {
  views::Widget* widget = dialog_delegate->GetWidget();
  CHECK(widget)
      << "SetDesiredBoundsDelegate() must be called after creating the widget.";
  dialog_delegate->set_desired_bounds_delegate(base::BindRepeating(
      [](views::Widget* widget,
         web_modal::ModalDialogHost* dialog_host) -> gfx::Rect {
        return GetModalDialogBounds(
            widget, dialog_host, widget->GetRootView()->GetPreferredSize({}));
      },
      widget, dialog_host));
}

}  // namespace

class BrowserModalHelper {
 public:
  static views::Widget* Show(std::unique_ptr<ui::DialogModel> dialog_model,
                             gfx::NativeWindow parent) {
    // TODO(crbug.com/41493925): Remove will_use_custom_frame once native frame
    // dialogs support autosize.
    bool will_use_custom_frame = views::DialogDelegate::CanSupportCustomFrame(
        parent ? CurrentBrowserModalClient()->GetDialogHostView(parent)
               : gfx::NativeView());
    auto dialog = views::BubbleDialogModelHost::CreateModal(
        std::move(dialog_model), ui::mojom::ModalType::kWindow,
        will_use_custom_frame);
    dialog->SetOwnedByWidget(views::WidgetDelegate::OwnedByWidgetPassKey());
    auto* widget = constrained_window::CreateBrowserModalDialogViews(
        std::move(dialog), parent);
    CHECK_EQ(widget->widget_delegate()->AsDialogDelegate()->use_custom_frame(),
             will_use_custom_frame);
    widget->Show();
    return widget;
  }
};

// static
void SetConstrainedWindowViewsClient(
    std::unique_ptr<ConstrainedWindowViewsClient> new_client) {
  CurrentBrowserModalClient() = std::move(new_client);
}

void UpdateWebContentsModalDialogPosition(
    views::Widget* widget,
    web_modal::WebContentsModalDialogHost* dialog_host) {
  gfx::Size size = widget->GetRootView()->GetPreferredSize({});
  // The host's maximum size reflects the clipping of child widgets to the host
  // window. GetModalDialogBounds() limits unclipped dialogs to the display work
  // area instead.
  if (!IsUnclippedChildModal(widget)) {
    gfx::Size max_size = dialog_host->GetMaximumDialogSize();
    // Enlarge the max size by the top border, as the dialog will be shifted
    // outside the area specified by the dialog host by this amount later.
    max_size.Enlarge(
        0, widget->non_client_view()->frame_view()->GetInsets().top());
    size.SetToMin(max_size);
  }
  UpdateModalDialogPosition(widget, dialog_host, size);
}

void UpdateWidgetModalDialogPosition(views::Widget* widget,
                                     web_modal::ModalDialogHost* dialog_host) {
  UpdateModalDialogPosition(widget, dialog_host,
                            widget->GetRootView()->GetPreferredSize({}));
}

content::WebContents* GetTopLevelWebContents(
    content::WebContents* initiator_web_contents) {
  // TODO(mcnee): While calling both `GetResponsibleWebContents` and
  // `GetTopLevelWebContents` appears redundant, there appears to still be cases
  // where users of guest view are not initializing the guest WebContents
  // properly, causing GetResponsibleWebContents to break. See
  // https://crbug.com/1325850
  // The order of composing these methods is arbitrary.
  return guest_view::GuestViewBase::GetTopLevelWebContents(
      initiator_web_contents->GetResponsibleWebContents());
}

views::Widget* ShowWebModalDialogViews(
    views::WidgetDelegate* dialog,
    content::WebContents* initiator_web_contents) {
  // For embedded WebContents, use the embedder's WebContents for constrained
  // window.
  content::WebContents* web_contents =
      GetTopLevelWebContents(initiator_web_contents);
  views::Widget* widget = CreateWebModalDialogViews(dialog, web_contents);

  // The widget should not be destroyed during the process of being shown.
  auto weak_widget = widget->GetWeakPtr();

  ShowModalDialog(widget->GetNativeWindow(), web_contents);

  CHECK(weak_widget);
  return widget;
}

std::unique_ptr<views::Widget> ShowWebModalDialogViewsOwned(
    views::WidgetDelegate* dialog,
    content::WebContents* initiator_web_contents,
    views::Widget::InitParams::Ownership expected_ownership) {
  views::Widget* widget =
      ShowWebModalDialogViews(dialog, initiator_web_contents);
  CHECK_EQ(widget->ownership(), expected_ownership);
  return base::WrapUnique<views::Widget>(widget);
}

// TODO(crbug.com/353174863): This currently creates a constrained dialog
// assumed to be constrained to the initial window hosting `web_contents`. This
// should be updated to follow `web_contents` as it is moved across windows.
views::Widget* CreateWebModalDialogViews(views::WidgetDelegate* dialog,
                                         content::WebContents* web_contents) {
  DCHECK_EQ(ui::mojom::ModalType::kChild, dialog->GetModalType());
  web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  web_modal::ModalDialogHost* const dialog_host =
      manager->delegate()->GetWebContentsModalDialogHost(web_contents);
  CHECK(dialog_host);

  // Use desktop widget so that it is not constrained by the boundary of the
  // host window. Preserve an explicit override already set on `dialog`.
  if (!dialog_host->ShouldConstrainDialogBoundsByHost()) {
    dialog->set_use_desktop_widget_override(true);
  }

  views::Widget* widget = views::DialogDelegate::CreateDialogWidget(
      dialog, gfx::NativeWindow(), dialog_host->GetHostView());
  std::unique_ptr<ModalDialogHostObserver> observer =
      std::make_unique<ModalDialogHostObserverViews>(
          dialog_host, widget, /*auto_update_position=*/false);
  widget->SetProperty(kModalDialogHostObserverKey, std::move(observer));
  ConfigureDesiredBoundsDelegate(dialog, dialog_host);
  widget->SetNativeWindowProperty(
      views::kWidgetIdentifierKey,
      const_cast<void*>(kConstrainedWindowWidgetIdentifier));

  return widget;
}

views::Widget* CreateBrowserModalDialogViews(
    std::unique_ptr<views::DialogDelegate> dialog,
    gfx::NativeWindow parent) {
  return CreateBrowserModalDialogViews(dialog.release(), parent);
}

views::Widget* CreateBrowserModalDialogViews(views::DialogDelegate* dialog,
                                             gfx::NativeWindow parent) {
  DCHECK_NE(ui::mojom::ModalType::kChild, dialog->GetModalType());
  DCHECK_NE(ui::mojom::ModalType::kNone, dialog->GetModalType());
  DCHECK(!parent || CurrentBrowserModalClient());

  gfx::NativeView parent_view =
      parent ? CurrentBrowserModalClient()->GetDialogHostView(parent)
             : gfx::NativeView();
  // On Aura platforms, a null parent view when a valid parent window exists
  // can cause widget initialization failures (e.g. parent/child hierarchy
  // mismatches). If the client cannot provide a host view, fallback to the
  // parent window itself.
#if defined(USE_AURA)
  if (!parent_view && parent) {
    parent_view = parent;
  }
#endif
  views::Widget* widget = views::DialogDelegate::CreateDialogWidget(
      dialog, gfx::NativeWindow(), parent_view);
  widget->SetNativeWindowProperty(
      views::kWidgetIdentifierKey,
      const_cast<void*>(kConstrainedWindowWidgetIdentifier));

  bool requires_positioning = dialog->use_custom_frame();

#if BUILDFLAG(IS_APPLE)
  // On Mac, window modal dialogs are displayed as sheets, so their position is
  // managed by the parent window.
  requires_positioning = false;
#endif

  if (!requires_positioning)
    return widget;

  ModalDialogHost* host =
      parent ? CurrentBrowserModalClient()->GetModalDialogHost(parent)
             : nullptr;
  if (host) {
    DCHECK_EQ(parent_view, host->GetHostView());
    std::unique_ptr<ModalDialogHostObserver> observer =
        std::make_unique<ModalDialogHostObserverViews>(
            host, widget, /*auto_update_position=*/true);
    widget->SetProperty(kModalDialogHostObserverKey, std::move(observer));
    widget->GetProperty(kModalDialogHostObserverKey)
        ->OnPositionRequiresUpdate();
    ConfigureDesiredBoundsDelegate(dialog, host);
  }

  return widget;
}

views::Widget* ShowBrowserModal(std::unique_ptr<ui::DialogModel> dialog_model,
                                gfx::NativeWindow parent) {
  return BrowserModalHelper::Show(std::move(dialog_model), parent);
}

views::Widget* ShowWebModal(std::unique_ptr<ui::DialogModel> dialog_model,
                            content::WebContents* web_contents) {
  content::WebContents* top_level_web_contents =
      web_contents ? GetTopLevelWebContents(web_contents) : nullptr;
  web_modal::WebContentsModalDialogManager* manager =
      top_level_web_contents
          ? web_modal::WebContentsModalDialogManager::FromWebContents(
                top_level_web_contents)
          : nullptr;
  if (manager && manager->delegate() &&
      manager->delegate()->GetWebContentsModalDialogHost(
          top_level_web_contents)) {
    return constrained_window::ShowWebModalDialogViews(
        views::BubbleDialogModelHost::CreateModal(std::move(dialog_model),
                                                  ui::mojom::ModalType::kChild)
            .release(),
        web_contents);
  }

  // Fallback to browser-modal dialog if web-modal is not supported.
  gfx::NativeWindow parent_window =
      web_contents ? web_contents->GetTopLevelNativeWindow()
                   : gfx::NativeWindow();
#if defined(USE_AURA)
  if (!parent_window && web_contents) {
    parent_window = web_contents->GetNativeView();
  }
#endif
  return constrained_window::ShowBrowserModal(std::move(dialog_model),
                                              parent_window);
}

bool SupportsGlobalScreenCoordinates() {
#if !BUILDFLAG(IS_OZONE)
  return true;
#else
  return ui::OzonePlatform::GetInstance()
      ->GetPlatformProperties()
      .supports_global_screen_coordinates;
#endif
}

bool PlatformClipsChildrenToViewport() {
#if BUILDFLAG(IS_LINUX)
  return true;
#else
  return false;
#endif
}

}  // namespace constrained_window
