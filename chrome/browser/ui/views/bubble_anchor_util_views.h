// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_BUBBLE_ANCHOR_UTIL_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_BUBBLE_ANCHOR_UTIL_VIEWS_H_

#include <optional>

#include "chrome/browser/ui/bubble_anchor_util.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

namespace content {
class WebContents;
}

namespace views {
class View;
}

class BrowserWindowInterface;

namespace bubble_anchor_util {

struct AnchorConfiguration {
  // The bubble anchor.
  views::BubbleAnchor anchor;

  // The element to be highlighted, or nullopt if it should not be used.
  std::optional<ui::ElementIdentifier> highlighted_element;

  // The arrow position for the bubble.
  views::BubbleBorder::Arrow bubble_arrow = views::BubbleBorder::TOP_LEFT;

  // The context to look up `highlighted_element` in. If null, it is looked up
  // in the context based on the bubble's anchor widget. Set this when the
  // element lives in a different context, e.g. a WebUI with its own element
  // context.
  ui::ElementContext highlighted_element_context;
};

// Returns the anchor configuration for bubbles that are aligned to the page
// info bubble.
AnchorConfiguration GetPageInfoAnchorConfiguration(
    BrowserWindowInterface* browser,
    Anchor = Anchor::kLocationBar);

// Returns the anchor configuration for the permission bubble. `web_contents`
// must not be null.
AnchorConfiguration GetPermissionPromptBubbleAnchorConfiguration(
    content::WebContents* web_contents);

// Returns the rect, in screen coordinates, to anchor a permission bubble for
// `web_contents` to when `GetPermissionPromptBubbleAnchorConfiguration()`
// returns a null anchor. `web_contents` must not be null. If `web_contents`
// has an overridden location bar (e.g. the Contextual Tasks side panel) or
// isn't hosted in a browser window, the rect is at the top of `web_contents`
// itself. Otherwise this returns `GetPageInfoAnchorRect()` for the window
// hosting `web_contents`.
gfx::Rect GetPermissionPromptBubbleAnchorRect(
    content::WebContents* web_contents);

// Returns the anchor configuration for bubbles that are aligned to the app menu
// button.
AnchorConfiguration GetAppMenuAnchorConfiguration(
    BrowserWindowInterface* browser);

// Returns the top trailing corner of `browser`'s contents area, inset by
// `kNoToolbarLeftOffset`, for anchoring a bubble with a `TOP_RIGHT` arrow
// (mirrored to `TOP_LEFT` in RTL) whose toolbar button isn't drawn (e.g. in
// fullscreen or in windows without a toolbar).
gfx::Rect GetNoToolbarAnchorRect(BrowserWindowInterface* browser);

// Returns `views::Widget::GetContentsView()` for `browser` (the whole window,
// not `BrowserView::GetContentsView()`), or nullptr if `browser`, its window,
// or its widget is unavailable.
views::View* GetWindowContentsView(BrowserWindowInterface* browser);

// Returns true if the given anchor can be used as a highlight.
bool IsHighlightable(views::BubbleAnchor anchor);

}  // namespace bubble_anchor_util

#endif  // CHROME_BROWSER_UI_VIEWS_BUBBLE_ANCHOR_UTIL_VIEWS_H_
