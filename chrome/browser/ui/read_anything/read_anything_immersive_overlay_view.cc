// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_immersive_overlay_view.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_immersive_web_view.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "printing/buildflags/buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_PRINTING)
#include "chrome/browser/printing/scoped_tab_print_target_override.h"
#include "ui/accessibility/accessibility_features.h"
#endif

ReadAnythingImmersiveOverlayView::ReadAnythingImmersiveOverlayView(
    ContentsWebView* contents_web_view)
    : contents_web_view_(contents_web_view) {
  SetLayoutManager(std::make_unique<views::FillLayout>());
  SetID(VIEW_ID_READ_ANYTHING_OVERLAY);
  SetVisible(false);

  webcontents_attached_subscription_ =
      contents_web_view_->AddWebContentsAttachedCallback(base::BindRepeating(
          &ReadAnythingImmersiveOverlayView::OnWebContentsAttached,
          base::Unretained(this)));
  webcontents_detached_subscription_ =
      contents_web_view_->AddWebContentsDetachedCallback(base::BindRepeating(
          &ReadAnythingImmersiveOverlayView::OnWebContentsDetached,
          base::Unretained(this)));

  // If the contents_web_view already has a web contents, attach to it.
  if (contents_web_view_->web_contents()) {
    OnWebContentsAttached(contents_web_view_);
  }
}

ReadAnythingImmersiveOverlayView::~ReadAnythingImmersiveOverlayView() {
  UnsubscribeFromController();
}

void ReadAnythingImmersiveOverlayView::OnWebContentsAttached(
    views::WebView* web_view) {
  SubscribeToController(web_view);
}

void ReadAnythingImmersiveOverlayView::SubscribeToController(
    views::WebView* web_view) {
  tabs::TabInterface* tab = GetTabInterface(web_view);
  if (!tab) {
    return;
  }

  controller_ = ReadAnythingController::From(tab);
  if (!controller_) {
    return;
  }
  controller_->AddImmersiveActivationObserver(this);
  controller_->AddObserver(this);
}

void ReadAnythingImmersiveOverlayView::OnWebContentsDetached(
    views::WebView* web_view) {
  UnsubscribeFromController();
}

void ReadAnythingImmersiveOverlayView::UnsubscribeFromController() {
  if (controller_) {
    controller_->RemoveImmersiveActivationObserver(this);
    controller_->RemoveObserver(this);
    controller_ = nullptr;
  }
}

void ReadAnythingImmersiveOverlayView::OnShowImmersive(
    ReadAnythingOpenTrigger trigger) {
  if (immersive_web_view_) {
    return;
  }

  if (controller_) {
    ShowUI(controller_->GetOrCreateWebUIWrapper(
               ReadAnythingController::WebUiOwner::kImmersiveOverlay),
           trigger);
  }
}

void ReadAnythingImmersiveOverlayView::OnCloseImmersive() {
  ReadAnythingContentsWrapper wrapper = CloseUI();
  CHECK(controller_);
  if (wrapper) {
    // Return the WebUI before ending the session, as the side panel does, so
    // Activate(false) observers see kController: the page handler sends it with
    // OnReadingModeHidden(), and the omnibox controller only re-shows its entry
    // point when no Reading Mode UI is showing.
    controller_->TransferWebUiOwnership(
        std::move(wrapper),
        ReadAnythingController::WebUiOwner::kImmersiveOverlay);
    controller_->OnEntryHidden();
  }
}

void ReadAnythingImmersiveOverlayView::OnDestroyed() {
  UnsubscribeFromController();
}

void ReadAnythingImmersiveOverlayView::ShowUI(
    ReadAnythingContentsWrapper contents_wrapper,
    ReadAnythingOpenTrigger trigger) {
  CHECK(!immersive_web_view_);
  // Record has_shown_ui() before constructing ReadAnythingImmersiveWebView,
  // because attaching the WebContents inside the constructor will trigger
  // OnVisibilityChanged and set has_shown_ui() to true even on first open.
  const bool has_shown_ui_before_attaching =
      controller_ && controller_->has_shown_ui();

  auto immersive_web_view = std::make_unique<ReadAnythingImmersiveWebView>(
      base::BindOnce(&ReadAnythingImmersiveOverlayView::OnShowUI,
                     base::Unretained(this), trigger),
      std::move(contents_wrapper).release());
  immersive_web_view_ = AddChildView(std::move(immersive_web_view));
  immersive_view_focus_subscription_ =
      immersive_web_view_->AddWebContentsFocusedCallback(base::BindRepeating(
          &ReadAnythingImmersiveOverlayView::OnImmersiveWebViewFocused,
          base::Unretained(this)));

  // Calling immersive_web_view_->ShowUI() is not necessary if it has
  // not been shown yet - the WebUI will call ShowUI() when it is ready. If the
  // UI has been shown once (e.g. from the Side Panel), the reused WebUI is
  // already available but won't send a new "showUI" message.
  // We manually call ShowUI() synchronously now that immersive_web_view_ is
  // attached to the view hierarchy so that RequestFocus() executes within the
  // active user gesture. This synchronous focus transition is required by
  // macOS.
  if (has_shown_ui_before_attaching) {
    immersive_web_view_->ShowUI();
  }
}

void ReadAnythingImmersiveOverlayView::OnShowUI(
    ReadAnythingOpenTrigger trigger) {
  SetVisible(true);

  // We set the underlying web contents to be not accessible while IRM is open,
  // so that it won't receive screen reader focus or be navigable by keyboard.
  scoped_accessibility_disconnecter_ =
      contents_web_view_->DisconnectWebContentsAccessibility();
  contents_view_focus_subscription_ =
      contents_web_view_->AddWebContentsFocusedCallback(base::BindRepeating(
          &ReadAnythingImmersiveOverlayView::OnCoveredWebContentsFocused,
          base::Unretained(this)));

  tabs::TabInterface* tab = GetTabInterface();
  if (tab && tab->CanShowModalUI()) {
    scoped_tab_modal_ui_ = tab->ShowModalUI();
  }

#if BUILDFLAG(ENABLE_PRINTING)
  // Print the IRM contents instead of the hidden main page while IRM is open.
  // TODO(crbug.com/481315131): Attribute these print jobs to the tab's page
  // (enterprise policy checks, title, and Save as PDF URL) before enabling
  // kImmersiveReadAnythingPrint.
  if (features::IsImmersiveReadAnythingPrintEnabled() && tab &&
      immersive_web_view_ && immersive_web_view_->GetWebContents()) {
    scoped_print_target_override_ =
        std::make_unique<printing::ScopedTabPrintTargetOverride>(
            *tab, *immersive_web_view_->GetWebContents());
  }
#endif

  GetViewAccessibility().AnnouncePolitely(l10n_util::GetStringUTF16(
      IDS_IMMERSIVE_READING_MODE_OPENED_ANNOUNCEMENT));

  DUMP_WILL_BE_CHECK(immersive_web_view_);
  // Only request focus if the tab is active so that an inactive tab in Split
  // View does not steal focus when its immersive overlay is shown.
  if (immersive_web_view_ && (!tab || tab->IsActivated())) {
    immersive_web_view_->RequestFocus();
  }

  CHECK(controller_);
  controller_->OnEntryShown(trigger);
}

ReadAnythingContentsWrapper ReadAnythingImmersiveOverlayView::CloseUI() {
  immersive_view_focus_subscription_ = {};
  contents_view_focus_subscription_ = {};
  weak_factory_.InvalidateWeakPtrs();
  SetVisible(false);

  // We want the main web contents to be accessible again if IRM is closed and
  // the main webpage is now visible.
  scoped_accessibility_disconnecter_.reset();

  scoped_tab_modal_ui_.reset();

#if BUILDFLAG(ENABLE_PRINTING)
  // Restore normal tab printing so subsequent print commands target the main
  // webpage once IRM is closed.
  if (features::IsImmersiveReadAnythingPrintEnabled()) {
    scoped_print_target_override_.reset();
  }
#endif

  CHECK(immersive_web_view_);
  const bool had_focus =
      GetFocusManager() && Contains(GetFocusManager()->GetFocusedView());
  std::unique_ptr<ReadAnythingImmersiveWebView> web_view =
      RemoveChildViewT(immersive_web_view_);
  immersive_web_view_ = nullptr;

  // Focus on the underlying web view if the immersive view had focus and the
  // widget is active, so that focus is not lost when the immersive view is
  // closed without activating an inactive window or stealing focus.
  if (contents_web_view_ && had_focus && GetWidget() &&
      GetWidget()->IsActive()) {
    contents_web_view_->RequestFocus();
  }

  return ReadAnythingContentsWrapper(web_view->TakeContentsWrapper());
}

base::CallbackListSubscription
ReadAnythingImmersiveOverlayView::AddWebViewFocusedCallback(
    base::RepeatingCallback<void(views::WebView*)> callback) {
  return focus_callback_list_.Add(std::move(callback));
}

void ReadAnythingImmersiveOverlayView::OnImmersiveWebViewFocused(
    views::WebView* web_view) {
  focus_callback_list_.Notify(web_view);
}

void ReadAnythingImmersiveOverlayView::OnCoveredWebContentsFocused(
    views::WebView*) {
  // Defer focus transfer until the synchronous focus update finishes: Aura's
  // FocusController skips nested focus changes while `updating_focus_` is set.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ReadAnythingImmersiveOverlayView::RefocusImmersiveWebView,
                     weak_factory_.GetWeakPtr()));
}

void ReadAnythingImmersiveOverlayView::RefocusImmersiveWebView() {
  if (!GetWidget()->IsActive()) {
    return;
  }
  tabs::TabInterface* tab = GetTabInterface();
  if (!tab || !tab->IsActivated()) {
    return;
  }
  // Because this task runs asynchronously, only redirect if the covered tab
  // still holds focus. Check the RenderWidgetHostView's native focus rather
  // than `contents_web_view_->HasFocus()`, because
  // `DisconnectWebContentsAccessibility()` sets `FocusBehavior::NEVER` so
  // FocusManager never marks `contents_web_view_` focused.
  content::RenderWidgetHostView* tab_rwhv =
      contents_web_view_->web_contents()->GetRenderWidgetHostView();
  if (!tab_rwhv || !tab_rwhv->HasFocus()) {
    return;
  }
  CHECK(immersive_web_view_);
  // Focus the WebContents directly rather than RequestFocus() on the WebView:
  // while `contents_web_view_` has FocusBehavior::NEVER, FocusManager can still
  // point at `immersive_web_view_` (making RequestFocus() a no-op). Focusing
  // the WebContents also delegates to IRM's active modal dialog if one is open.
  immersive_web_view_->web_contents()->Focus();
}

tabs::TabInterface* ReadAnythingImmersiveOverlayView::GetTabInterface(
    views::WebView* web_view) {
  views::WebView* view_to_use = web_view ? web_view : contents_web_view_.get();
  if (!view_to_use || !view_to_use->web_contents()) {
    return nullptr;
  }
  return tabs::TabInterface::MaybeGetFromContents(
      view_to_use->web_contents());
}

BEGIN_METADATA(ReadAnythingImmersiveOverlayView)
END_METADATA
