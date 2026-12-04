// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace views {
class BubbleDialogModelHost;
}  // namespace views

namespace ttc {

class TtcViewDelegate;

// Ephemeral confirmation UI for a single Human-on-the-Loop (HOTL) prompt.
// Outlines `target_bounds` over `anchor_view` with a click-through highlight
// widget and shows an inactive Yes/No bubble beside it. Follows window and
// anchor bounds changes while open. Destroying this object closes both widgets
// without sending an answer to `delegate`.
class TtcConfirmationView : public views::ViewObserver,
                            public views::WidgetObserver {
 public:
  // How far the highlight border extends outside the target element.
  static constexpr int kHighlightThickness = 3;

  // `anchor_view` is the view showing the confirmed tab's page, and
  // `target_bounds` is in DIPs relative to `anchor_view`. `delegate` must
  // outlive this object.
  TtcConfirmationView(views::View& anchor_view,
                      TtcViewDelegate& delegate,
                      const gfx::Rect& target_bounds);
  TtcConfirmationView(const TtcConfirmationView&) = delete;
  TtcConfirmationView& operator=(const TtcConfirmationView&) = delete;
  ~TtcConfirmationView() override;

  // Shows the highlight and bubble if `target_bounds` is visible inside
  // `anchor_view`, returning true. Otherwise returns false without answering
  // `delegate`. May be called at most once.
  bool Show();

  // Closes the bubble if open, invoking `OnBubbleClosed()` synchronously to
  // answer false via `delegate`.
  void Close();

  // views::ViewObserver:
  void OnViewVisibleBoundsChanged(views::View* observed_view) override;
  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override;
  void OnViewRemovedFromWidget(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  // views::WidgetObserver:
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  void OnWidgetShowStateChanged(views::Widget* widget) override;
  void OnWidgetDestroyed(views::Widget* widget) override;

  views::Widget* highlight_widget_for_testing() const {
    return highlight_widget_.get();
  }
  views::Widget* bubble_widget_for_testing() const {
    return bubble_widget_.get();
  }

  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kYesButtonElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kNoButtonElementId);

 private:
  std::optional<gfx::Rect> ComputeHighlightScreenBounds() const;
  void UpdateBounds();
  void StopObserving();
  void OnBubbleClosed(views::Widget::ClosedReason reason);

  raw_ptr<views::View> anchor_view_;
  const raw_ref<TtcViewDelegate> delegate_;
  const gfx::Rect target_bounds_;

  bool shown_ = false;

  // Outlines the target element without intercepting input events.
  std::unique_ptr<views::Widget> highlight_widget_;

  // Declared before `bubble_widget_` because `CreateBubble()` requires the
  // delegate to outlive the widget.
  std::unique_ptr<views::BubbleDialogModelHost> bubble_delegate_;
  std::unique_ptr<views::Widget> bubble_widget_;

  std::optional<views::View::ScopedNotifyObserversOnVisibleBoundsChanged>
      visible_bounds_subscription_;
  base::ScopedObservation<views::View, views::ViewObserver>
      anchor_view_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      anchor_widget_observation_{this};

  // Declared last so destruction invalidates `OnBubbleClosed` before closing
  // `bubble_widget_`.
  base::WeakPtrFactory<TtcConfirmationView> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_
