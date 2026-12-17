// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_BROWSER_TEST_HELPER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_BROWSER_TEST_HELPER_H_

#include <string>
#include <string_view>

#include "base/test/test_future.h"
#include "content/public/browser/web_contents_observer.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace text_selection {

// Waits for the first non-empty Blink text selection update on `web_contents`.
class TextSelectionWaiter : public content::WebContentsObserver {
 public:
  explicit TextSelectionWaiter(content::WebContents* web_contents);
  TextSelectionWaiter(const TextSelectionWaiter&) = delete;
  TextSelectionWaiter& operator=(const TextSelectionWaiter&) = delete;
  ~TextSelectionWaiter() override;

  // content::WebContentsObserver:
  void OnTextSelectionChanged(content::RenderFrameHost* render_frame_host,
                              std::u16string_view selected_text) override;

  std::u16string Wait();

 private:
  base::test::TestFuture<std::u16string> future_;
};

struct ElementDragPoints {
  float start_x;
  float end_x;
  float center_y;
};

// Begins a mouse drag across `element_id` inside local-root `frame` without
// releasing the left button and waits until Blink delivers the text selection
// IPC. `frame` must be a main frame or cross-process subframe so its viewport
// coordinates match its `RenderWidgetHost`.
ElementDragPoints StartDragSelectElement(content::RenderFrameHost* frame,
                                         std::string_view element_id);

void EndDragSelectElement(content::RenderFrameHost* frame,
                          const ElementDragPoints& pts);

void DragSelectElement(content::RenderFrameHost* frame,
                       std::string_view element_id);

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_BROWSER_TEST_HELPER_H_
