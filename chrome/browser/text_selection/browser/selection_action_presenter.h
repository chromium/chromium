// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PRESENTER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PRESENTER_H_

namespace content {
class RenderFrameHost;
}  // namespace content

namespace gfx {
class Rect;
}  // namespace gfx

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

struct ClassifiedSelection;
struct SelectionAction;

// UI seam implemented by the Views layer (and test doubles) to display or
// dismiss the non-activating selection action affordance.
class SelectionActionPresenter {
 public:
  virtual ~SelectionActionPresenter() = default;

  // Displays the action UI anchored to `anchor_rect_in_screen` (global screen
  // DIP coordinates) for `primary_action` and `selection`, originating from
  // `source_frame`.
  virtual void Show(tabs::TabInterface& tab,
                    content::RenderFrameHost& source_frame,
                    const gfx::Rect& anchor_rect_in_screen,
                    const SelectionAction& primary_action,
                    const ClassifiedSelection& selection) = 0;

  // Immediately hides any visible action UI.
  virtual void Hide() = 0;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_SELECTION_ACTION_PRESENTER_H_
