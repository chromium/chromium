// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_VIEW_H_
#define CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_VIEW_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"

namespace text_selection {

// Non-activating floating pill bubble anchored near a webpage text selection.
// Created via `CreateWidget()` as a `views::ScopedWidget` so the widget closes
// and destroys synchronously while keeping the delegate alive until teardown
// completes.
class TextSelectionActionBubbleView : public views::BubbleDialogDelegate {
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kActionButtonElementId);

  // Creates a `CLIENT_OWNS_WIDGET` bubble parented to `parent_window` without
  // showing it yet; call `widget->ShowInactive()` to display. Returns an empty
  // `ScopedWidget` if `parent_window` has no open top-level `views::Widget`,
  // `anchor_rect_in_screen` is empty, or `pill_label` is empty.
  static views::ScopedWidget CreateWidget(
      gfx::NativeView parent_window,
      const gfx::Rect& anchor_rect_in_screen,
      const gfx::Rect& container_bounds_in_screen,
      const std::u16string& pill_label,
      const std::u16string& accessible_name,
      base::OnceClosure on_action_clicked,
      views::ScopedWidget::OnCloseCallback on_widget_closed =
          base::DoNothing());

  TextSelectionActionBubbleView(const TextSelectionActionBubbleView&) = delete;
  TextSelectionActionBubbleView& operator=(
      const TextSelectionActionBubbleView&) = delete;
  ~TextSelectionActionBubbleView() override;

  // views::BubbleDialogDelegate:
  gfx::Rect GetBubbleBounds() override;
  void OnBubbleWidgetClosing() override;

 private:
  class ParentWidgetObserver;

  TextSelectionActionBubbleView(gfx::NativeView parent_window,
                                views::Widget& parent_widget,
                                const gfx::Rect& anchor_rect_in_screen,
                                const gfx::Rect& container_bounds_in_screen,
                                const std::u16string& pill_label,
                                const std::u16string& accessible_name,
                                base::OnceClosure on_action_clicked);

  void CloseWidget(views::Widget::ClosedReason reason);
  void OnActionButtonPressed();

  gfx::Rect original_anchor_rect_;
  gfx::Rect container_bounds_;
  base::OnceClosure on_action_clicked_;
  bool closing_ = false;
  std::unique_ptr<ParentWidgetObserver> parent_widget_observer_;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_VIEW_H_
