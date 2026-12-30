// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_config.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_client.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "components/omnibox/common/omnibox_metrics_utils.h"
#include "content/public/browser/web_contents.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "content/public/browser/render_widget_host_view.h"
#endif

// static
std::unique_ptr<OmniboxPopupLocationBarHost>
OmniboxPopupLocationBarHost::Create(
    views::View* host_view,
    LocationBar* location_bar,
    OmniboxController* controller,
    base::RepeatingCallback<views::View*()> on_blurred_by_deactivation) {
  auto host = base::WrapUnique(
      new OmniboxPopupLocationBarHost(host_view, location_bar, controller,
                                      std::move(on_blurred_by_deactivation)));
  host->Initialize();
  return host;
}

OmniboxPopupLocationBarHost::~OmniboxPopupLocationBarHost() {
  // Destroy `pool_client_` before clearing `content_` so `RemoveHost()` can
  // park an idle popup or see whether this host closed holding the last popup
  // of its kind.
  pool_client_.reset();
  Observe(nullptr);
  widget_observations_.RemoveAllObservations();
  location_bar_observation_.Reset();
  content_observation_.Reset();
  host_view_observation_.Reset();
  if (OmniboxFullPopupWebUIContent* content = content_) {
    content_ = nullptr;
    host_view_->RemoveChildViewT(content);
  }
}

base::ScopedClosureRunner
OmniboxPopupLocationBarHost::BlockReleaseForTesting() {
  CHECK_IS_TEST();
  release_blockers_for_testing_++;
  return base::ScopedClosureRunner(base::BindOnce(
      [](base::WeakPtr<OmniboxPopupLocationBarHost> host) {
        if (host) {
          host->release_blockers_for_testing_--;
        }
      },
      weak_factory_.GetWeakPtr()));
}

OmniboxPopupWebUIBaseContent*
OmniboxPopupLocationBarHost::GetOrCreateWebUIContentForTesting() {
  CHECK_IS_TEST();
  EnsureWebUIContent();
  return content_;
}

void OmniboxPopupLocationBarHost::Show() {
  EnsureWebUIContent();
  const bool was_shown = IsShown();
  ObserveWidgets();
  content_->SetVisible(true);
  if (!was_shown) {
    is_content_presented_ = false;
    const base::TimeTicks show_request_time = base::TimeTicks::Now();
    // Reloads a crashed page and reattaches the WebContents detached on hide.
    content_->ShowUI();
    // Re-observe in case `ShowUI()` replaced a crashed `WebContents`.
    Observe(content_->GetWrappedWebContents());
    // As `OmniboxPopupPresenterBase::ShowWidget()` does, report the content as
    // presented only once the compositor shows it, so that a pending context
    // menu (see `OmniboxFullPopupWebUIContent::ShowPendingContextMenuIfReady()`)
    // doesn't open before the first frame.
    views::Widget* widget = host_view_->GetWidget();
    if (ui::Compositor* compositor =
            widget ? widget->GetCompositor() : nullptr) {
      compositor->RequestPresentationTimeForNextFrame(base::BindOnce(
          &OmniboxPopupLocationBarHost::OnContentPresented,
          presentation_weak_factory_.GetWeakPtr(), show_request_time));
    } else {
      is_content_presented_ = true;
      content_->OnPopupWidgetPresentedChanged(true);
      if (pool_client_) {
        pool_client_->OnPopupPresented();
      }
    }
  }
  content_->UpdateAimButtonVisibility();
  UpdateLayout();
  if (!was_shown) {
    // `NativeViewHost` shows the reattached page's native view only in its
    // next layout, and on macOS a hidden view can't become first responder.
    // Lay out now, so `RequestFocus()` can focus the page. Lay out the whole
    // widget, so the view is shown at its final position: the page reports an
    // unbounded element's bounds relative to it.
    if (views::Widget* widget = host_view_->GetWidget()) {
      widget->LayoutRootViewIfNecessary();
    }
  }
  SendScreenOrigin();
}

void OmniboxPopupLocationBarHost::OnContentPresented(
    base::TimeTicks show_request_time,
    const gfx::PresentationFeedback& feedback) {
  if (!IsShown()) {
    return;
  }
  is_content_presented_ = true;
  content_->OnPopupWidgetPresentedChanged(true);
  if (pool_client_) {
    pool_client_->OnPopupPresented();
  }
  if (feedback.failed()) {
    return;
  }
  const bool is_first_show = !has_logged_first_paint_;
  has_logged_first_paint_ = true;
  omnibox::RecordPopupShowToPaintDuration(
      GetPopupMetricPrefix(), feedback.timestamp - show_request_time,
      is_first_show,
      pool_client_ ? std::optional<bool>(content_taken_from_other_window_)
                   : std::nullopt);
}

void OmniboxPopupLocationBarHost::Hide() {
  presentation_weak_factory_.InvalidateWeakPtrs();
  if (!content_) {
    return;
  }
  // Always drop a pending context menu request and reset the presented state,
  // even when not shown, so neither can carry over to a later show.
  is_content_presented_ = false;
  content_->CancelPendingContextMenuRequest();
  content_->OnPopupWidgetPresentedChanged(false);
  if (IsShown()) {
    ClearFocusFromContent();
    // Clearing focus can synchronously blur the omnibox and re-enter `Hide()`
    // via `SetPopupState(kNone)`.
    if (!IsShown()) {
      return;
    }
    content_->SetVisible(false);
    content_->HideUI();
    if (pool_client_) {
      pool_client_->OnPopupHidden();
    }
  }
}

void OmniboxPopupLocationBarHost::RequestFocus() {
  // Only a shown host has the page attached. While hidden, `content_` may have
  // detached its WebContents, and `GetWebContents()` would then create and
  // attach a new blank one, so use the wrapped WebContents.
  if (!IsShown()) {
    return;
  }
  content_->RequestFocus();
  // Focus the page as well: if `content_` already has views focus,
  // `RequestFocus()` does nothing.
  if (content::WebContents* web_contents = content_->GetWrappedWebContents()) {
    web_contents->Focus();
  }
}

bool OmniboxPopupLocationBarHost::IsShown() const {
  return content_ && content_->GetVisible();
}

bool OmniboxPopupLocationBarHost::IsBrowserOrPopupActive() {
  views::Widget* browser_widget = GetBrowserWidget();
  return browser_widget && browser_widget->IsActive();
}

OmniboxPopupWebUIBaseContent* OmniboxPopupLocationBarHost::GetWebUIContent() {
  return content_;
}

void OmniboxPopupLocationBarHost::OnOmniboxFocused() {
  if (content_) {
    return;
  }
  // Take or create a page when this window has none (e.g. skipped prewarming,
  // another window took its popup, or the pool dropped it), waiting if another
  // window's popup is still loading.
  if (pool_client_) {
    pool_client_->RequestWebUIContents(
        base::BindOnce(&OmniboxPopupLocationBarHost::EnsureWebUIContent,
                       weak_factory_.GetWeakPtr()));
    return;
  }
  CreateContent(/*contents=*/nullptr);
}

void OmniboxPopupLocationBarHost::SetPermissionPromptShowing(bool showing) {}

bool OmniboxPopupLocationBarHost::IsClosePrevented() const {
  return false;
}

bool OmniboxPopupLocationBarHost::CompletedFirstVisuallyNonEmptyPaint() {
  return content_ && content_->CompletedFirstVisuallyNonEmptyPaint();
}

void OmniboxPopupLocationBarHost::DeactivateAndKillFocus() {
  // Blurs the omnibox through `OnViewBlurred()` if `content_` has views focus.
  ClearFocusFromContent();
  if (controller_->edit_model()->has_focus()) {
    BlurForFocusLoss();
  }
}

bool OmniboxPopupLocationBarHost::DeferReshowPopup() {
  return false;
}

void OmniboxPopupLocationBarHost::OnPopupHandlerReady() {
  SendScreenOrigin();
}

OmniboxPopupState OmniboxPopupLocationBarHost::GetSharedPopupKind() const {
  return OmniboxPopupState::kFull;
}

std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
OmniboxPopupLocationBarHost::ReleaseWebUIContents() {
  return ReleaseWebUIContentsInternal(/*notify_delegate=*/true);
}

std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
OmniboxPopupLocationBarHost::ReleaseWebUIContentsForClose() {
  return ReleaseWebUIContentsInternal(/*notify_delegate=*/false);
}

bool OmniboxPopupLocationBarHost::CanReleaseWebUIContents() {
  return content_ && !IsShown() && !IsClosePrevented() &&
         release_blockers_for_testing_ == 0 &&
         content_->CanReleaseContentsWrapper();
}

OmniboxPopupWebUIBaseContent* OmniboxPopupLocationBarHost::AdoptWebUIContents(
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) {
  CHECK(contents);
  CHECK(!content_);
  // Popups are shared within a profile.
  CHECK_EQ(webui::GetUserProfile(contents->web_contents()),
           location_bar_->GetProfile());
  TRACE_EVENT0("omnibox", "OmniboxPopupLocationBarHost::AdoptWebUIContents");
  CreateContent(std::move(contents));
  // The page may have painted in its previous window, which told only that
  // window's delegate.
  if (CompletedFirstVisuallyNonEmptyPaint()) {
    if (OmniboxPopupPresenterDelegate* delegate =
            location_bar_->GetPresenterDelegate()) {
      delegate->OnPopupFirstVisuallyNonEmptyPaint();
    }
  }
  return content_;
}

views::Widget* OmniboxPopupLocationBarHost::GetBrowserWidget() const {
  views::Widget* widget = host_view_->GetWidget();
  return widget ? widget->GetTopLevelWidget() : nullptr;
}

std::string_view OmniboxPopupLocationBarHost::GetPopupMetricPrefix() const {
  return kFullWebUIPopupMetricPrefix;
}

void OmniboxPopupLocationBarHost::DidStopLoading() {
  if (pool_client_) {
    pool_client_->OnWebUIContentsLoaded(/*can_schedule_spare=*/!IsShown() ||
                                        is_content_presented_);
  }
}

bool OmniboxPopupLocationBarHost::ShouldReceiveFocus() const {
  return true;
}

std::unique_ptr<OmniboxPopupDeactivationBlocker>
OmniboxPopupLocationBarHost::CreateDeactivationBlocker() {
  return nullptr;
}

OmniboxController* OmniboxPopupLocationBarHost::GetOmniboxController() {
  return &controller_.get();
}

void OmniboxPopupLocationBarHost::OnLocationBarBoundsChanged() {
  SendScreenOrigin();
}

void OmniboxPopupLocationBarHost::OnViewBoundsChanged(
    views::View* observed_view) {
  UpdateLayout();
}

void OmniboxPopupLocationBarHost::OnViewAddedToWidget(
    views::View* observed_view) {
  if (observed_view != &*host_view_ || !IsShown()) {
    return;
  }
  ObserveWidgets();
  SendScreenOrigin();
}

void OmniboxPopupLocationBarHost::OnViewBlurred(views::View* observed_view) {
  // Focus moving within the omnibox, e.g. to `LocationBarView` on
  // `FocusLocation()`, isn't a blur. Deactivating the window is, as for
  // `OmniboxViewViews`.
  if (observed_view != content_ || IsViewsFocusInOmnibox()) {
    return;
  }
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  if (TabDragController::IsActive() && IsBrowserOrPopupActive() &&
      focus_manager && !focus_manager->GetFocusedView()) {
    // `TabDragController::SaveFocus()` cleared views focus as a tab drag
    // starts, before `LocationBarView::OnTabDraggingStatusChanged()` runs
    // later in the same task. Defer the blur, so `LocationBarView` still sees
    // the omnibox focused, and blurs and refocuses it as it does for the popup
    // widget. The posted task blurs if `LocationBarView` didn't, e.g. if no
    // drag started.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&OmniboxPopupLocationBarHost::BlurIfFocusLeftOmnibox,
                       focus_weak_factory_.GetWeakPtr()));
    return;
  }
  BlurForFocusLoss();
}

void OmniboxPopupLocationBarHost::OnViewFocused(views::View* observed_view) {
  if (observed_view != content_ || IsShown()) {
    return;
  }
  // Something restored views focus to the hidden `content_`, e.g.
  // `TabDragController::RestoreFocus()` after a drag that `LocationBarView`
  // didn't handle. Clear it in a posted task, since clearing focus now would
  // re-enter `FocusManager`.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OmniboxPopupLocationBarHost::ClearFocusFromHiddenContent,
                     focus_weak_factory_.GetWeakPtr()));
}

OmniboxPopupLocationBarHost::OmniboxPopupLocationBarHost(
    views::View* host_view,
    LocationBar* location_bar,
    OmniboxController* controller,
    base::RepeatingCallback<views::View*()> on_blurred_by_deactivation)
    : host_view_(CHECK_DEREF(host_view)),
      location_bar_(CHECK_DEREF(location_bar)),
      controller_(CHECK_DEREF(controller)),
      on_blurred_by_deactivation_(std::move(on_blurred_by_deactivation)) {
  host_view_observation_.Observe(host_view);
  location_bar_observation_.Observe(location_bar);
}

void OmniboxPopupLocationBarHost::Initialize() {
  // Join the profile's pool before prewarming so prewarming can see other
  // windows' popups.
  pool_client_ = OmniboxPopupWebUIPoolClient::CreateIfSharingEnabled(
      *this, location_bar_->GetProfile());
  if (!pool_client_ || !pool_client_->SkipPrewarmIfSharedContentExists()) {
    CreateContent(/*contents=*/nullptr);
    if (pool_client_) {
      pool_client_->OnWebUIContentCreated();
    }
  }
}

void OmniboxPopupLocationBarHost::ClearFocusFromHiddenContent() {
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  if (content_ && !IsShown() && focus_manager &&
      content_->Contains(focus_manager->GetFocusedView())) {
    ClearFocusFromContent();
  }
}

void OmniboxPopupLocationBarHost::BlurIfFocusLeftOmnibox() {
  if (controller_->edit_model()->has_focus() && !IsViewsFocusInOmnibox()) {
    BlurForFocusLoss();
  }
}

void OmniboxPopupLocationBarHost::BlurForFocusLoss() {
  // Query the top-level widget via `IsBrowserOrPopupActive()`: in macOS
  // fullscreen, the host view lives in a non-activatable overlay widget.
  const bool is_window_active = IsBrowserOrPopupActive();
#if BUILDFLAG(IS_LINUX)
  // Widget activation is still being updated here, so check once it settles,
  // e.g. after an owned bubble took activation from the browser window.
  if (!is_window_active) {
    BlurIfWindowInactiveSoon();
    return;
  }
#endif  // BUILDFLAG(IS_LINUX)
  OmniboxPopupViewFullWebUI::BlurOmnibox(*controller_, is_window_active,
                                         /*should_keep_popup_open=*/false,
                                         [] {});
  if (host_view_->GetWidget() && !is_window_active) {
    // `FocusManager::StoreFocusedView()` stores `content_` after `Blur()`
    // returns. Replace it with a view that refocuses the omnibox on
    // reactivation (by default `host_view_`, e.g. `LocationBarView`), and which
    // `RestoreFocusedView()` can focus even if `content_` was hidden.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &OmniboxPopupLocationBarHost::StoreLocationBarForReactivation,
            focus_weak_factory_.GetWeakPtr()));
  }
}

#if BUILDFLAG(IS_LINUX)
void OmniboxPopupLocationBarHost::BlurIfWindowInactive() {
  deferred_blur_subscriptions_.clear();
  // Focus came back, e.g. the window was reactivated, or the omnibox was
  // blurred another way.
  if (IsViewsFocusInOmnibox() || !controller_->edit_model()->has_focus()) {
    return;
  }
  views::Widget* browser_widget = GetBrowserWidget();
  if (OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive(
          *controller_, browser_widget)) {
    deferred_blur_subscriptions_ =
        OmniboxPopupViewFullWebUI::RegisterDeferredBlurCallbacks(
            *browser_widget,
            base::BindRepeating(
                &OmniboxPopupLocationBarHost::BlurIfWindowInactiveSoon,
                focus_weak_factory_.GetWeakPtr()));
    return;
  }
  // Closing the popup and hiding `content_` clear stored focus on them (see
  // `LocationBarView::OnPopupStateChanged()` and `ClearFocusFromContent()`),
  // so replace `content_` with the reactivation focus view only after
  // blurring.
  const bool is_window_active = IsBrowserOrPopupActive();
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  const bool should_store_focus =
      !is_window_active && content_ && focus_manager &&
      focus_manager->GetStoredFocusView() == content_;
  OmniboxPopupViewFullWebUI::BlurOmnibox(*controller_, is_window_active,
                                         /*should_keep_popup_open=*/false,
                                         [] {});
  if (should_store_focus) {
    focus_manager->SetStoredFocusView(OnBlurredByDeactivation());
  }
}

void OmniboxPopupLocationBarHost::BlurIfWindowInactiveSoon() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OmniboxPopupLocationBarHost::BlurIfWindowInactive,
                     focus_weak_factory_.GetWeakPtr()));
}
#endif  // BUILDFLAG(IS_LINUX)

bool OmniboxPopupLocationBarHost::IsViewsFocusInOmnibox() const {
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  if (!focus_manager) {
    return false;
  }
  views::View* focused = focus_manager->GetFocusedView();
  return focused &&
         (focused == &*host_view_ || (content_ && content_->Contains(focused)));
}

views::View* OmniboxPopupLocationBarHost::OnBlurredByDeactivation() {
  return on_blurred_by_deactivation_ ? on_blurred_by_deactivation_.Run()
                                     : &*host_view_;
}

void OmniboxPopupLocationBarHost::StoreLocationBarForReactivation() {
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  if (!content_ || !focus_manager ||
      focus_manager->GetStoredFocusView() != content_) {
    return;
  }
  if (IsBrowserOrPopupActive()) {
    // The window was reactivated before this task ran, e.g. as the window a
    // tab was dragged out into closes. `FocusManager` can't restore focus to
    // the hidden `content_` and leaves it stored, so restore focus to the
    // reactivation focus view instead, unless something else already took
    // focus.
    // TODO(crbug.com/584371333): Let the host name the view to store when
    // `FocusManager` stores focus, instead of swapping it in a posted task
    // (see crrev.com/c/8787982). That would remove this task, its Mac line
    // and this branch.
    if (!focus_manager->GetFocusedView()) {
      if (views::View* restore_view = OnBlurredByDeactivation()) {
        focus_manager->SetFocusedViewWithReason(
            restore_view,
            views::FocusManager::FocusChangeReason::kFocusRestore);
      } else {
        focus_manager->SetStoredFocusView(nullptr);
      }
    }
    return;
  }
  focus_manager->SetStoredFocusView(OnBlurredByDeactivation());
#if BUILDFLAG(IS_MAC)
  // While inactive, take native first responder away from the WebView, so
  // reactivation doesn't focus the page (WebView::OnWebContentsFocused())
  // before the posted refocus runs.
  focus_manager->ClearNativeFocus();
#endif
}

void OmniboxPopupLocationBarHost::ClearFocusFromContent() {
  views::FocusManager* focus_manager = host_view_->GetFocusManager();
  if (!content_ || !focus_manager) {
    return;
  }
  const bool stored_in_content =
      content_->Contains(focus_manager->GetStoredFocusView());
  const bool focused_in_content =
      content_->Contains(focus_manager->GetFocusedView());
  if (stored_in_content) {
    focus_manager->SetStoredFocusView(nullptr);
  }
  if (focused_in_content) {
    focus_manager->ClearFocus();
    return;
  }
#if BUILDFLAG(IS_MAC)
  content::WebContents* web_contents = content_->GetWrappedWebContents();
  const bool native_focus_in_content =
      web_contents && web_contents->GetRenderWidgetHostView() &&
      web_contents->GetRenderWidgetHostView()->HasFocus();
  // Clear native focus if `content_` still holds Cocoa first responder, or as
  // a fallback if `content_` is still the stored focus view (for instance,
  // after `RenderWidgetHostViewMac::HasFocus()` flips to false on window
  // deactivation, or inside `Blur()` during `SetFocusedViewWithReason()` before
  // the target view's `Focus()`). Skip the fallback when `kFocusNativeView`
  // changed focus, since another WebView (e.g. a click in the tab contents)
  // already took Cocoa first responder. Clearing native focus before
  // `SetVisible(false)` prevents AppKit from walking the key-view loop onto
  // the tab's WebView when hiding the first responder.
  if (native_focus_in_content ||
      (stored_in_content &&
       focus_manager->focus_change_reason() !=
           views::FocusManager::FocusChangeReason::kFocusNativeView)) {
    focus_manager->ClearNativeFocus();
  }
#endif
}

void OmniboxPopupLocationBarHost::EnsureWebUIContent() {
  if (content_) {
    return;
  }
  if (pool_client_ &&
      pool_client_->TakeAndAdoptIdleWebUIContents(
          OmniboxPopupWebUIPoolClient::ContentSource::kTakenOnDemand)) {
    return;
  }
  CreateContent(/*contents=*/nullptr);
  if (pool_client_) {
    pool_client_->OnWebUIContentCreated();
  }
}

void OmniboxPopupLocationBarHost::CreateContent(
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) {
  CHECK(!content_);
  const bool adopted = contents != nullptr;
  content_ =
      host_view_->AddChildView(std::make_unique<OmniboxFullPopupWebUIContent>(
          this, /*sizer=*/nullptr,
          OmniboxPopupContentConfig::ForFullInLocationBar(),
          &location_bar_.get(), &controller_.get(), std::move(contents)));
  content_->SetVisible(false);
  content_observation_.Observe(content_);
  Observe(content_->GetWrappedWebContents());
  content_taken_from_other_window_ = adopted;
}

void OmniboxPopupLocationBarHost::UpdateLayout() {
  const gfx::Rect bounds = host_view_->GetLocalBounds();
  if (!content_ || bounds.width() == 0) {
    return;
  }
  // Keep `content_` above children that `host_view_` adds later.
  host_view_->ReorderChildView(content_, -1);
  content_->SetBoundsRect(bounds);
  // `host_view_` may have moved within the browser window.
  SendScreenOrigin();
}

void OmniboxPopupLocationBarHost::OnWidgetBoundsChanged(
    views::Widget* widget,
    const gfx::Rect& new_bounds) {
  SendScreenOrigin();
}

void OmniboxPopupLocationBarHost::OnWidgetDestroying(views::Widget* widget) {
  widget_observations_.RemoveObservation(widget);
}

void OmniboxPopupLocationBarHost::ObserveWidgets() {
  widget_observations_.RemoveAllObservations();
  for (views::Widget* widget : {host_view_->GetWidget(), GetBrowserWidget()}) {
    if (widget && !widget_observations_.IsObservingSource(widget)) {
      widget_observations_.AddObservation(widget);
    }
  }
}

void OmniboxPopupLocationBarHost::SendScreenOrigin() {
  // Without a widget, `GetBoundsInScreen()` returns view-relative bounds.
  if (!IsShown() || !content_->GetWidget()) {
    return;
  }
  // The handler drops origins that the page already has.
  if (OmniboxPopupHandler* handler = content_->popup_handler()) {
    handler->SetScreenOrigin(content_->GetBoundsInScreen().origin());
  }
}

std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
OmniboxPopupLocationBarHost::ReleaseWebUIContentsInternal(
    bool notify_delegate) {
  CHECK(content_);
  CHECK(!IsShown());
  TRACE_EVENT0("omnibox", "OmniboxPopupLocationBarHost::ReleaseWebUIContents");
  // Stop observing `content_` before clearing focus so `ClearFocus()` cannot
  // re-enter `OnViewBlurred()`. Clearing focus before removal releases native
  // focus (such as Cocoa first responder on macOS) as well as Views focus.
  content_observation_.Reset();
  ClearFocusFromContent();
  Observe(nullptr);
  is_content_presented_ = false;
  presentation_weak_factory_.InvalidateWeakPtrs();
  focus_weak_factory_.InvalidateWeakPtrs();
#if BUILDFLAG(IS_LINUX)
  deferred_blur_subscriptions_.clear();
#endif  // BUILDFLAG(IS_LINUX)
  OmniboxFullPopupWebUIContent* content = content_;
  content_ = nullptr;
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents =
      content->ReleaseContentsWrapper();
  host_view_->RemoveChildViewT(content);
  if (notify_delegate) {
    if (OmniboxPopupPresenterDelegate* delegate =
            location_bar_->GetPresenterDelegate()) {
      delegate->OnPopupWebUIContentsReleased();
    }
  }
  return contents;
}
