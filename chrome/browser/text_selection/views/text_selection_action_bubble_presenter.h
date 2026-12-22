// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_PRESENTER_H_
#define CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_PRESENTER_H_

#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "ui/views/widget/scoped_widget.h"

namespace text_selection {

// Concrete Views implementation of `SelectionActionPresenter` that owns and
// positions a `TextSelectionActionBubbleView` for the active tab selection.
class TextSelectionActionBubblePresenter : public SelectionActionPresenter {
 public:
  TextSelectionActionBubblePresenter();
  TextSelectionActionBubblePresenter(
      const TextSelectionActionBubblePresenter&) = delete;
  TextSelectionActionBubblePresenter& operator=(
      const TextSelectionActionBubblePresenter&) = delete;
  ~TextSelectionActionBubblePresenter() override;

  // SelectionActionPresenter:
  void Show(tabs::TabInterface& tab,
            content::RenderFrameHost& source_frame,
            const gfx::Rect& anchor_rect_in_screen,
            const SelectionAction& primary_action,
            const ClassifiedSelection& selection) override;
  void Hide() override;

 private:
  views::ScopedWidget bubble_widget_;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_VIEWS_TEXT_SELECTION_ACTION_BUBBLE_PRESENTER_H_
