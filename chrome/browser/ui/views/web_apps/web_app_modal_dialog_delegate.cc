// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_apps/web_app_modal_dialog_delegate.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/extensions/security_dialog_tracker.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace web_app {

bool IsWidgetCurrentSizeSmallerThanPreferredSize(
    views::Widget* widget,
    MaxAllowedShrinkage shrinkage) {
  CHECK(widget);
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/567218109): Remove this workaround when the
  // MaxAllowedShrinkage-based origin visibility protection is removed.
  // The app shim can asynchronously report this initial placeholder after the
  // dialog is sized. It mirrors ui::kWindowSizeDeterminedLater, which cannot be
  // included here because it requires Objective-C++.
  if (widget->GetWindowBoundsInScreen() == gfx::Rect(0, 0, 1, 1)) {
    return false;
  }
#endif
  views::View* contents_view = widget->GetContentsView();
  CHECK(contents_view);

  const gfx::Size& current_size = widget->GetSize();
  const gfx::Size preferred_size = contents_view->GetPreferredSize();
  int min_width = preferred_size.width() - shrinkage.max_width_shrinkage;
  int min_height = preferred_size.height() - shrinkage.max_height_shrinkage;
  if (current_size.width() < min_width || current_size.height() < min_height) {
    return true;
  }

  // Ensure views layout is up to date before checking visibility bounds.
  widget->LayoutRootViewIfNecessary();

  // Check if the app origin/version label is visible within the dialog.
  // In a small window or when scrolled/clipped, the origin label may be
  // occluded or cut off by the scroll view viewport fold.
  views::View* origin_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kSimpleInstallDialogAppInfoLabel,
          views::ElementTrackerViews::GetContextForWidget(widget));
  if (origin_view && contents_view->Contains(origin_view)) {
    if (origin_view->IsDrawn()) {
      if (origin_view->size().IsEmpty()) {
        return true;
      }
      const gfx::Rect visible_bounds = origin_view->GetVisibleBounds();
      if (visible_bounds != origin_view->GetLocalBounds()) {
        return true;
      }
    }
  }

  return false;
}

WebAppModalDialogDelegate::WebAppModalDialogDelegate(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents) {}

WebAppModalDialogDelegate::~WebAppModalDialogDelegate() = default;

void WebAppModalDialogDelegate::OnWidgetShownStartTracking(
    views::Widget* dialog_widget) {
  occlusion_observation_.Observe(dialog_widget);
  widget_observation_.Observe(dialog_widget);
  extensions::SecurityDialogTracker::GetInstance()->AddSecurityDialog(
      dialog_widget);
}

void WebAppModalDialogDelegate::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE) {
    CloseDialogAsIgnoredSoon();
  }
}

void WebAppModalDialogDelegate::WebContentsDestroyed() {
  CloseDialogAsIgnored();
}

void WebAppModalDialogDelegate::PrimaryPageChanged(content::Page& page) {
  CloseDialogAsIgnored();
}

void WebAppModalDialogDelegate::OnWidgetDestroyed(views::Widget* widget) {
  widget_observation_.Reset();
}

void WebAppModalDialogDelegate::OnOcclusionStateChanged(bool occluded) {
  // If a picture-in-picture window is occluding the dialog, force it to close
  // to prevent spoofing.
  if (occluded) {
    PictureInPictureWindowManager::ExitPictureInPictureSoon();
  }
}

void WebAppModalDialogDelegate::CloseDialogAsIgnoredSoon() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&WebAppModalDialogDelegate::CloseDialogAsIgnored,
                     GetWeakPtr()));
}

void WebAppModalDialogDelegate::MaybeRestoreFocusToInstallPageAction() {
  content::WebContents* contents = web_contents();
  if (!contents) {
    return;
  }
  tabs::TabInterface* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  if (!tab) {
    return;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser) {
    return;
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return;
  }
  page_actions::PageActionViewInterface* page_action_interface =
      browser_view->toolbar_button_provider()->GetPageActionViewInterface(
          kActionInstallPwa);
  if (!page_action_interface) {
    return;
  }
  views::View* anchor_view =
      page_action_interface->GetBubbleAnchor().GetIfView();
  if (anchor_view && anchor_view->GetVisible()) {
    anchor_view->RequestFocus();
  }
}

}  // namespace web_app
