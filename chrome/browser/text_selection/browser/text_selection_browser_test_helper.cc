// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_browser_test_helper.h"

#include <string>
#include <string_view>

#include "base/check.h"
#include "base/check_op.h"
#include "base/values.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"

namespace text_selection {
namespace {

ElementDragPoints GetElementDragPoints(content::RenderFrameHost* frame,
                                       std::string_view element_id) {
  CHECK(frame);
  CHECK(!frame->GetParent() || frame->IsCrossProcessSubframe());
  const std::string script = content::JsReplace(
      R"(
        (() => {
          const el = document.getElementById($1);
          if (!el) {
            throw new Error('Element not found: ' + $1);
          }
          const r = el.getBoundingClientRect();
          return [Math.max(0, Math.floor(r.left) - 1), Math.ceil(r.right) + 1,
                  Math.round((r.top + r.bottom) / 2)];
        })();
      )",
      element_id);
  const content::EvalJsResult result = content::EvalJs(frame, script);
  CHECK(result.is_ok()) << result.ExtractError();
  const base::ListValue& list = result.ExtractList();
  CHECK_EQ(list.size(), 3u);
  return ElementDragPoints{
      static_cast<float>(list[0].GetDouble()),
      static_cast<float>(list[1].GetDouble()),
      static_cast<float>(list[2].GetDouble()),
  };
}

}  // namespace

TextSelectionWaiter::TextSelectionWaiter(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents) {}

TextSelectionWaiter::~TextSelectionWaiter() = default;

void TextSelectionWaiter::OnTextSelectionChanged(
    content::RenderFrameHost* render_frame_host,
    std::u16string_view selected_text) {
  if (!selected_text.empty() && !future_.IsReady()) {
    future_.SetValue(std::u16string(selected_text));
  }
}

std::u16string TextSelectionWaiter::Wait() {
  return future_.Take();
}

ElementDragPoints StartDragSelectElement(content::RenderFrameHost* frame,
                                         std::string_view element_id) {
  CHECK(frame);
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(frame);
  CHECK(web_contents);
  const ElementDragPoints pts = GetElementDragPoints(frame, element_id);
  content::RenderWidgetHost* rwh = frame->GetRenderWidgetHost();
  CHECK(rwh);
  TextSelectionWaiter waiter(web_contents);

  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  mouse_down.click_count = 1;
  mouse_down.SetPositionInWidget(pts.start_x, pts.center_y);
  mouse_down.SetPositionInScreen(pts.start_x, pts.center_y);
  rwh->ForwardMouseEvent(mouse_down);

  blink::WebMouseEvent mouse_move(
      blink::WebInputEvent::Type::kMouseMove,
      blink::WebInputEvent::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_move.button = blink::WebPointerProperties::Button::kLeft;
  mouse_move.SetPositionInWidget(pts.end_x, pts.center_y);
  mouse_move.SetPositionInScreen(pts.end_x, pts.center_y);
  rwh->ForwardMouseEvent(mouse_move);

  EXPECT_FALSE(waiter.Wait().empty());
  return pts;
}

void EndDragSelectElement(content::RenderFrameHost* frame,
                          const ElementDragPoints& pts) {
  CHECK(frame);
  CHECK(!frame->GetParent() || frame->IsCrossProcessSubframe());
  content::RenderWidgetHost* rwh = frame->GetRenderWidgetHost();
  CHECK(rwh);
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  mouse_up.click_count = 1;
  mouse_up.SetPositionInWidget(pts.end_x, pts.center_y);
  mouse_up.SetPositionInScreen(pts.end_x, pts.center_y);
  rwh->ForwardMouseEvent(mouse_up);
}

void DragSelectElement(content::RenderFrameHost* frame,
                       std::string_view element_id) {
  const ElementDragPoints pts = StartDragSelectElement(frame, element_id);
  EndDragSelectElement(frame, pts);
}

}  // namespace text_selection
