// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/test/browser_test_utils.h"

#import <AppKit/AppKit.h>

#include <optional>
#include <utility>

#include "content/browser/web_contents/web_contents_impl.h"
#import "content/browser/web_contents/web_contents_view_mac.h"
#import "content/browser/web_contents/web_drag_dest_mac.h"
#include "content/public/browser/web_contents.h"
#include "content/test/browser_test_utils_internal_mac.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/cocoa/drag_coordinator.h"
#include "ui/gfx/native_ui_types.h"

namespace content {

namespace {

bool g_simulated_left_button_down = false;

WebDragDest* GetWebDragDest(WebContents* web_contents) {
  if (!web_contents) {
    return nil;
  }
  auto* outermost_contents =
      static_cast<WebContentsImpl*>(web_contents->GetOutermostWebContents());
  if (!outermost_contents || !outermost_contents->GetView()) {
    return nil;
  }
  return static_cast<WebContentsViewMac*>(outermost_contents->GetView())
      ->drag_dest();
}

}  // namespace

bool EnableNativeWindowActivation() {
  // Do not downgrade the activation policy.
  if (NSApp.activationPolicy > NSApplicationActivationPolicyProhibited) {
    return true;
  }

  // NSApplicationActivationPolicyAccessory is the least permissive policy that
  // still allows for programmatic activation.
  return [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory]
             ? true
             : false;
}

bool IsDragCanceledForTesting(WebContents* web_contents) {
  WebDragDest* drag_dest = GetWebDragDest(web_contents);
  return !drag_dest || [drag_dest isDragCanceledForTesting];
}

void CleanupDragStateForTesting(WebContents* web_contents) {
  if (WebDragDest* drag_dest = GetWebDragDest(web_contents)) {
    [drag_dest cleanupDragState];
  }
}

void ResetSimulatedMousePressForDragForTesting() {
  if (g_simulated_left_button_down) {
    g_simulated_left_button_down = false;
    ui::SetMouseEventCountersForTesting(/*counters=*/std::nullopt);
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/std::nullopt);
  }
  ui::ClearLeftMousePressForDrag();
}

void UpdateSimulatedMousePressForDragForTesting(
    WebContents* web_contents,
    blink::WebInputEvent::Type type,
    blink::WebMouseEvent::Button button) {
  if (type == blink::WebInputEvent::Type::kMouseDown &&
      button == blink::WebMouseEvent::Button::kLeft) {
    if (NSView* target =
            web_contents->GetRenderWidgetHostView()
                ? web_contents->GetContentNativeView().GetNativeNSView()
                : nil) {
      g_simulated_left_button_down = true;
      ui::SetPressedMouseButtonsForTesting(/*buttons=*/1u << 0);
      ui::SetMouseEventCountersForTesting(std::pair{1u, 1u});
      ui::RecordLeftMousePressForDrag(target);
    }
    return;
  }

  if ((type == blink::WebInputEvent::Type::kMouseUp &&
       (button == blink::WebMouseEvent::Button::kLeft ||
        button == blink::WebMouseEvent::Button::kNoButton)) ||
      ((type == blink::WebInputEvent::Type::kMouseMove ||
        type == blink::WebInputEvent::Type::kMouseLeave) &&
       button == blink::WebMouseEvent::Button::kNoButton &&
       g_simulated_left_button_down)) {
    ResetSimulatedMousePressForDragForTesting();
  }
}

}  // namespace content
