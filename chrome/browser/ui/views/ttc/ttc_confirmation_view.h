// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace views {
class BubbleDialogModelHost;
class View;
}  // namespace views

namespace ttc {

class TtcViewDelegate;

// Ephemeral confirmation UI for a single Human-on-the-Loop (HOTL) prompt.
// Outlines `target_bounds` over `anchor_view` with a click-through highlight
// widget and shows an inactive Yes/No bubble beside it. Destroying this object
// closes both widgets without sending an answer to `delegate`.
class TtcConfirmationView {
 public:
  // How far the highlight border extends outside the target element.
  static constexpr int kHighlightThickness = 3;

  // `anchor_view` is the view showing the confirmed tab's page. Both
  // `anchor_view` and `delegate` must outlive this object. `target_bounds` is
  // in DIPs relative to `anchor_view`.
  TtcConfirmationView(views::View& anchor_view,
                      TtcViewDelegate& delegate,
                      const gfx::Rect& target_bounds);
  TtcConfirmationView(const TtcConfirmationView&) = delete;
  TtcConfirmationView& operator=(const TtcConfirmationView&) = delete;
  ~TtcConfirmationView();

  // Shows the highlight and bubble if `target_bounds` is visible inside
  // `anchor_view`, returning true. Otherwise denies via `delegate` and returns
  // false. May be called at most once.
  bool Show();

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
  void OnBubbleClosed(views::Widget::ClosedReason reason);

  const raw_ref<views::View> anchor_view_;
  const raw_ref<TtcViewDelegate> delegate_;
  const gfx::Rect target_bounds_;

  bool shown_ = false;

  // Outlines the target element without intercepting input events.
  std::unique_ptr<views::Widget> highlight_widget_;

  // Declared before `bubble_widget_` because `CreateBubble()` requires the
  // delegate to outlive the widget.
  std::unique_ptr<views::BubbleDialogModelHost> bubble_delegate_;
  std::unique_ptr<views::Widget> bubble_widget_;

  // Declared last so destruction invalidates `OnBubbleClosed` before closing
  // `bubble_widget_`.
  base::WeakPtrFactory<TtcConfirmationView> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_UI_VIEWS_TTC_TTC_CONFIRMATION_VIEW_H_
