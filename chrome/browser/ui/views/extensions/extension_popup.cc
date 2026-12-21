// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extension_popup.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/extensions/security_dialog_tracker.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/web_modal/web_modal_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_client_view.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/wm/core/window_animations.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/message_loop/message_pump_apple.h"
#endif

constexpr gfx::Size ExtensionPopup::kMinSize;
constexpr gfx::Size ExtensionPopup::kMaxSize;

// The most recently constructed popup; used for testing purposes.
ExtensionPopup* g_last_popup_for_testing = nullptr;

namespace {

// Returns true if `anchor` is a view that isn't drawn, e.g. a toolbar button
// while fullscreen hides the toolbar on platforms without immersive mode.
bool IsAnchorViewHidden(views::BubbleAnchor anchor) {
  views::View* view = anchor.GetIfView();
  return view && !view->IsDrawn();
}

}  // namespace

// static
ExtensionPopup* ExtensionPopup::last_popup_for_testing() {
  return g_last_popup_for_testing;
}

// static
ExtensionPopup& ExtensionPopup::ShowPopup(
    BrowserWindowInterface* browser,
    std::unique_ptr<extensions::ExtensionViewHost> host,
    views::BubbleAnchor anchor,
    views::BubbleBorder::Arrow arrow,
    PopupShowAction show_action,
    ShowPopupCallback callback,
    bool activate) {
  CHECK(activate || base::FeatureList::IsEnabled(features::kAgents));
  auto* popup = new ExtensionPopup(browser, std::move(host), anchor, arrow,
                                   show_action, std::move(callback));
  views::Widget* widget = views::BubbleDialogDelegateView::CreateBubble(popup);
  CHECK(widget);
  // A platform window's activatability is fixed when its widget is created, so
  // create it activatable and only make the delegate refuse activation. This
  // lets the popup be activated later.
  if (!activate) {
    popup->SetCanActivate(false);
  }

  // Check that the preferred adjustment is set to mirror to match
  // the assumption in the logic to calculate max bounds.
  CHECK_EQ(popup->GetBubbleFrameView()->GetPreferredArrowAdjustment(),
           views::BubbleFrameView::PreferredArrowAdjustment::kMirror,
           base::NotFatalUntil::M162);

#if defined(USE_AURA)
  gfx::NativeView native_view = popup->GetWidget()->GetNativeView();
  wm::SetWindowVisibilityAnimationType(
      native_view, wm::WINDOW_VISIBILITY_ANIMATION_TYPE_VERTICAL);
  wm::SetWindowVisibilityAnimationVerticalPosition(native_view, -3.0f);
#endif
  return *popup;
}

void ExtensionPopup::Activate() {
  CHECK(base::FeatureList::IsEnabled(features::kAgents));
  SetCanActivate(true);
  if (GetWidget()->IsVisible()) {
    GetWidget()->Activate();
  }
}

ExtensionPopup::~ExtensionPopup() {
  // Ensure `extension_view_` is destroyed before `host_`.
  if (extension_view_) {
    RemoveChildViewT(std::exchange(extension_view_, nullptr));
  }

  // The ExtensionPopup may close before it was ever shown. If so, indicate such
  // through the callback.
  if (shown_callback_) {
    std::move(shown_callback_).Run(nullptr);
  }

  if (g_last_popup_for_testing == this) {
    g_last_popup_for_testing = nullptr;
  }
}

gfx::Size ExtensionPopup::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  // Constrain the size to popup min/max.
  gfx::Size sz = views::View::CalculatePreferredSize(available_size);
  sz.SetToMax(kMinSize);
  sz.SetToMin(kMaxSize);
  return sz;
}

void ExtensionPopup::AddedToWidget() {
  BubbleDialogDelegateView::AddedToWidget();

  // Remove the Escape accelerator from DialogClientView so that key events for
  // Escape are passed to the contained WebContents / ExtensionViewHost rather
  // than being intercepted by views::FocusManager.
  if (auto* client_view = GetDialogClientView()) {
    client_view->RemoveAccelerator(
        ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  }

  const gfx::RoundedCornersF& radii = GetBubbleFrameView()->GetRoundedCorners();
  CHECK_EQ(radii.upper_left(), radii.upper_right());
  CHECK_EQ(radii.lower_left(), radii.lower_right());

  const bool contents_has_rounded_corners =
      extension_view_->holder()->SetNativeViewCornerRadii(radii);
  SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(
      contents_has_rounded_corners ? 0 : radii.upper_left(), 0,
      contents_has_rounded_corners ? 0 : radii.lower_left(), 0)));
}

views::View* ExtensionPopup::GetInitiallyFocusedView() {
  return extension_view_;
}

void ExtensionPopup::OnWidgetDestroying(views::Widget* widget) {
  BubbleDialogDelegateView::OnWidgetDestroying(widget);
  anchor_widget_observation_.Reset();
  extension_registry_observation_.Reset();
  security_dialog_tracker_observation_.Reset();
  if (extension_view_) {
    RemoveChildViewT(std::exchange(extension_view_, nullptr));
  }
  host_.reset();
  browser_ = nullptr;
}

void ExtensionPopup::OnWidgetTreeActivated(views::Widget* root_widget,
                                           views::Widget* active_widget) {
  // The widget is shown asynchronously and may take a long time to appear, so
  // only close if it's actually been shown.
  if (!GetWidget()->IsVisible()) {
    return;
  }

  // Close the popup on the activation of any widget in the anchor widget tree,
  // unless if the extension is blocked by DevTools inspection or JS dialogs.
  // We cannot close the popup on deactivation because the user may want to
  // leave the popup open to look at the info there while working on other
  // apps or browser windows.
  // TODO(crbug.com/326681253): don't show the popup if it might cover
  // security-sensitive UIs.
  if (active_widget != GetWidget()) {
    // Ignore activation of child/descendant widgets belonging to this popup.
    if (extensions::SecurityDialogTracker::IsWidgetOrDescendantOf(
            active_widget, GetWidget())) {
      return;
    }

    if (extensions::SecurityDialogTracker::GetInstance()
            ->BrowserHasVisibleSecurityDialogs(browser_, GetWidget())) {
      // Defer to avoid reentrant focus and window activation changes in
      // FocusController while the security dialog is in the middle of being
      // shown.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&ExtensionPopup::CloseIfSecurityDialogPresent,
                         deferred_close_weak_ptr_factory_.GetWeakPtr()));
      return;
    }

    // A popup that can't activate, e.g. one shown for a hover, is closed by
    // whoever showed it.
    if (!CanActivate()) {
      return;
    }
    CloseUnlessBlockedByInspectionOrJSDialog();
  }
}

gfx::Size ExtensionPopup::GetMinBounds() {
  return kMinSize;
}

gfx::Size ExtensionPopup::GetMaxBounds() {
#if BUILDFLAG(IS_OZONE)
  // Some platforms like wayland don't allow clients to know the global
  // coordinates of the window. This means in those platforms we have no way to
  // calculate exact space available based on the position of the parent window.
  // So simply fall back on default max.
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    return kMaxSize;
  }
#endif

  gfx::Size available_space;
  if (GetAnchor().IsNull()) {
    // Without an anchor view, the popup hangs from `GetAnchorRect()`, the top
    // trailing corner of the contents area. `arrow()` is already mirrored in
    // RTL by `SetArrowWithoutResizing()`.
    const gfx::Rect anchor_rect = GetAnchorRect();
    available_space = GetAvailableSpaceToPlaceBubble(
        arrow(), anchor_rect,
        display::Screen::Get()
            ->GetDisplayNearestPoint(anchor_rect.CenterPoint())
            .work_area());
  } else {
    available_space =
        BubbleDialogDelegate::GetMaxAvailableScreenSpaceToPlaceBubble(
            GetAnchor(), arrow(), adjust_if_offscreen(),
            views::BubbleFrameView::PreferredArrowAdjustment::kMirror);
  }

  gfx::Size max_size = kMaxSize;
  max_size.SetToMin(available_space);
  max_size.SetToMax(kMinSize);

  return max_size;
}

void ExtensionPopup::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  CHECK(host_);
  if (extension->id() == host_->extension_id()) {
    // To ensure |extension_view_| cannot receive any messages that cause it to
    // try to access the host during Widget closure, destroy it immediately.
    if (extension_view_) {
      RemoveChildViewT(std::exchange(extension_view_, nullptr));
    }

    host_.reset();
    // Stop observing the registry immediately to prevent any subsequent
    // notifications, since Widget::Close is asynchronous.
    CHECK(extension_registry_observation_.IsObserving(),
          base::NotFatalUntil::M162);
    extension_registry_observation_.Reset();

    CloseDeferredIfNecessary();
  }
}

void ExtensionPopup::DocumentOnLoadCompletedInPrimaryMainFrame() {
  // Show when the content finishes loading and its width is computed.
  ShowBubble();
  Observe(nullptr);
}

void ExtensionPopup::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (!tab_strip_model->empty() && selection.active_tab_changed()) {
    CloseDeferredIfNecessary();
  }
}

void ExtensionPopup::OnSecurityDialogAdded(views::Widget* widget) {
  // Don't close if the security dialog belongs to this popup.
  if (extensions::SecurityDialogTracker::IsWidgetOrDescendantOf(widget,
                                                                GetWidget())) {
    return;
  }

  // Defer to avoid reentrant focus and window activation changes in
  // FocusController while the security dialog is in the middle of being shown.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ExtensionPopup::CloseIfSecurityDialogPresent,
                                deferred_close_weak_ptr_factory_.GetWeakPtr()));
}

ExtensionPopup::ExtensionPopup(
    BrowserWindowInterface* browser,
    std::unique_ptr<extensions::ExtensionViewHost> host,
    views::BubbleAnchor anchor,
    views::BubbleBorder::Arrow arrow,
    PopupShowAction show_action,
    ShowPopupCallback callback)
    : BubbleDialogDelegateView(
          IsAnchorViewHidden(anchor) ? views::BubbleAnchor() : anchor,
          IsAnchorViewHidden(anchor) ? views::BubbleBorder::TOP_RIGHT : arrow,
          views::BubbleBorder::STANDARD_SHADOW,
          /*autosize=*/true),
      browser_(browser),
      host_(std::move(host)),
      show_action_(show_action),
      shown_callback_(std::move(callback)),
      deferred_close_weak_ptr_factory_(this) {
  g_last_popup_for_testing = this;
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  set_use_round_corners(false);

  set_margins(gfx::Insets());
  SetLayoutManager(std::make_unique<views::FillLayout>());

  // A hidden anchor has no meaningful screen bounds; anchor to the top
  // trailing corner of the contents area instead.
  if (IsAnchorViewHidden(anchor)) {
    SetAnchorWidget(
        BrowserView::GetBrowserViewForBrowser(browser_)->GetWidget());
    SetAnchorRect(bubble_anchor_util::GetNoToolbarAnchorRect(browser_));
  }

  // Set the default value before initializing |extension_view_| to use
  // the correct value while calculating max bounds.
  set_adjust_if_offscreen(views::PlatformStyle::kAdjustBubbleIfOffscreen);

  // The popup is not shown until the page finishes its first load (see the
  // has_loaded_once() branch below), so a user is waiting on a load that
  // PerformanceManager would otherwise treat as a background load. Taken
  // before the view is initialized, since that can start the renderer
  // synchronously. See crbug.com/549552319.
  if (!host_->has_loaded_once()) {
    withheld_from_view_ =
        performance_manager::PageLiveStateDecorator::MarkWithheldFromView(
            host_->host_contents());
  }

  extension_view_ = AddChildView(std::make_unique<ExtensionViewViews>(
      browser_->GetProfile(), host_.get()));
  extension_view_->SetContainer(this);
  extension_view_->Init();

  // See comments in OnWidgetActivationChanged().
  set_close_on_deactivate(false);

  browser_->GetTabStripModel()->AddObserver(this);

  CHECK(anchor_widget());
  anchor_widget_observation_.Observe(anchor_widget()->GetPrimaryWindowWidget());

  security_dialog_tracker_observation_.Observe(
      extensions::SecurityDialogTracker::GetInstance());

  // Handle the containing view calling window.close();
  // The base::Unretained() below is safe because this object owns `host_`, so
  // the callback will never fire if `this` is deleted.
  host_->SetCloseHandler(base::BindOnce(
      &ExtensionPopup::HandleCloseExtensionHost, base::Unretained(this)));

  extension_registry_observation_.Observe(
      extensions::ExtensionRegistry::Get(host_->browser_context()));

  // If the host had somehow finished loading, then we'd miss the notification
  // and not show.  This seems to happen in single-process mode.
  if (host_->has_loaded_once()) {
    ShowBubble();
  } else {
    // Wait to show the popup until the contained host finishes loading.
    Observe(host_->host_contents());
  }
}

void ExtensionPopup::ShowBubble() {
  // Don't show the popup if there are visible security dialogs. This protects
  // the security dialogs from spoofing.
  if (extensions::SecurityDialogTracker::GetInstance()
          ->BrowserHasVisibleSecurityDialogs(browser_, GetWidget())) {
    withheld_from_view_.reset();
    CloseDeferredIfNecessary();
    return;
  }

  if (CanActivate()) {
    GetWidget()->Show();
  } else {
    GetWidget()->ShowInactive();
    // Focus the contents once the popup is activated.
    GetWidget()->GetFocusManager()->SetStoredFocusView(extension_view_);
  }
  withheld_from_view_.reset();

  // Focus on the host contents when the bubble is first shown.
  if (CanActivate()) {
    host_->host_contents()->Focus();
  }

  if (show_action_ == PopupShowAction::kShowAndInspect) {
    DevToolsWindow::OpenDevToolsWindow(
        host_->host_contents(), DevToolsToggleAction::ShowConsolePanel(),
        DevToolsOpenedByAction::kContextMenuInspect);
  }

  if (shown_callback_) {
    std::move(shown_callback_).Run(host_.get());
  }
}

void ExtensionPopup::CloseIfSecurityDialogPresent() {
  if (!browser_ || !host_) {
    return;
  }

  if (extensions::SecurityDialogTracker::GetInstance()
          ->BrowserHasVisibleSecurityDialogs(browser_, GetWidget())) {
    CloseDeferredIfNecessary(views::Widget::ClosedReason::kLostFocus);
  }
}

void ExtensionPopup::CloseUnlessBlockedByInspectionOrJSDialog() {
  if (!browser_ || !host_) {
    return;
  }

  // Don't close if an app modal dialog is showing.
  javascript_dialogs::AppModalDialogQueue* app_modal_queue =
      javascript_dialogs::AppModalDialogQueue::GetInstance();
  CHECK(app_modal_queue);
  if (app_modal_queue->HasActiveDialog()) {
    return;
  }

  // Don't close if a web modal dialog (e.g. webauthn security key dialog) is
  // showing.
  if (web_modal::WebContentsHasActiveWebModal(host_->host_contents())) {
    return;
  }

  // Don't close if the extension page is under inspection in a DevTools window.
  if (DevToolsWindow::GetInstanceForInspectedWebContents(
          host_->host_contents())) {
    return;
  }

  CloseDeferredIfNecessary(views::Widget::ClosedReason::kLostFocus);
}

void ExtensionPopup::CloseDeferredIfNecessary(
    views::Widget::ClosedReason reason) {
#if BUILDFLAG(IS_MAC)
  // On Mac, defer close if we're in a nested run loop (for example, showing a
  // context menu) to avoid messaging deallocated objects.
  if (base::message_pump_apple::IsHandlingSendEvent()) {
    deferred_close_weak_ptr_factory_.InvalidateWeakPtrs();
    auto weak_ptr = deferred_close_weak_ptr_factory_.GetWeakPtr();
    CFRunLoopPerformBlock(CFRunLoopGetCurrent(), kCFRunLoopDefaultMode, ^{
      if (weak_ptr) {
        weak_ptr->GetWidget()->CloseWithReason(reason);
      }
    });
    return;
  }
#endif  // BUILDFLAG(IS_MAC)

  GetWidget()->CloseWithReason(reason);
}

void ExtensionPopup::HandleCloseExtensionHost(extensions::ExtensionHost* host) {
  CHECK_EQ(host, host_.get(), base::NotFatalUntil::M162);
  CloseDeferredIfNecessary();
}

BEGIN_METADATA(ExtensionPopup)
END_METADATA
