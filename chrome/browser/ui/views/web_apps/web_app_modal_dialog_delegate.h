// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_MODAL_DIALOG_DELEGATE_H_
#define CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_MODAL_DIALOG_DELEGATE_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_observer.h"
#include "chrome/browser/picture_in_picture/scoped_picture_in_picture_occlusion_observation.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/widget/widget_observer.h"

namespace views {
class Widget;
}

namespace web_app {

// Defines the maximum allowed width and height shrinkage (in pixels) from the
// preferred size of a dialog before it is considered too small/occluded and
// automatically closed to prevent UI spoofing.
struct MaxAllowedShrinkage {
  int max_width_shrinkage;
  int max_height_shrinkage;
};

inline constexpr MaxAllowedShrinkage kSimpleMaxShrinkage = {40, 20};
inline constexpr MaxAllowedShrinkage kDetailedMaxShrinkage = {100, 75};
inline constexpr MaxAllowedShrinkage kDiyMaxShrinkage = {50, 50};
inline constexpr MaxAllowedShrinkage kLaunchMaxShrinkage = {50, 50};

// For some browser windows that are smaller in size, the install dialog's
// current size is smaller than the preferred size, leading to important
// security information (such as the app origin) being occluded. This function
// performs the comparison between the sizes, and additionally verifies that the
// origin label is fully visible within the dialog, preventing security
// spoofing. This serves as a stop-gap fix for crbug.com/384962294 and
// crbug.com/506830581.
// TODO(crbug.com/346974105): Remove once tab modal dialogs can be sized
// irrespective of the size of the browser window triggering it.
bool IsWidgetCurrentSizeSmallerThanPreferredSize(views::Widget* widget,
                                                 MaxAllowedShrinkage shrinkage);

// Base class for modal web app dialogs (install, launch, etc.)
// Covers common functionality for web app modal dialogs, such as closing on
// tab changes, closing on occlusion by the picture in picture dialog, and
// widget destruction.
class WebAppModalDialogDelegate : public ui::DialogModelDelegate,
                                  public content::WebContentsObserver,
                                  public PictureInPictureOcclusionObserver,
                                  public views::WidgetObserver {
 public:
  explicit WebAppModalDialogDelegate(content::WebContents* web_contents);
  ~WebAppModalDialogDelegate() override;

  // Once the dialog is shown, start tracking the widget for:
  // 1. Observing it to prevent picture in picture occlusion.
  // 2. Observing it for size changes so that it can be closed if needed.
  // 3. Tracking it as a security dialog so that extension popups do not appear
  // over it.
  void OnWidgetShownStartTracking(views::Widget* dialog_widget);

  // content::WebContentsObserver overrides:
  void OnVisibilityChanged(content::Visibility visibility) override;
  void WebContentsDestroyed() override;
  void PrimaryPageChanged(content::Page& page) override;

  // views::WidgetObserver override:
  void OnWidgetDestroyed(views::Widget* widget) override;

  // PictureInPictureOcclusionObserver overrides:
  void OnOcclusionStateChanged(bool occluded) override;

 protected:
  // Handle dialog close due to non-user actions - tab switch, navigation, etc.
  virtual void CloseDialogAsIgnored() = 0;

  // Returns a WeakPtr from the leaf subclass's WeakPtrFactory so posted tasks
  // are invalidated before the subclass destructor runs.
  virtual base::WeakPtr<WebAppModalDialogDelegate> GetWeakPtr() = 0;

  // Posts `CloseDialogAsIgnored()` asynchronously on the current sequence to
  // avoid re-entrantly destroying the dialog widget manager or `this` while
  // Widget::Show() or observer notifications are on the call stack.
  void CloseDialogAsIgnoredSoon();

  // Attempts to restore focus to the PWA install page action button
  // (kActionInstallPwa) in the toolbar if the dialog is closing, provided the
  // tab and window are still active and the page action icon is visible.
  void MaybeRestoreFocusToInstallPageAction();

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  ScopedPictureInPictureOcclusionObservation occlusion_observation_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_MODAL_DIALOG_DELEGATE_H_
