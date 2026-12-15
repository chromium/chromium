// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_TEST_BROWSER_TEST_UTILS_INTERNAL_MAC_H_
#define CONTENT_TEST_BROWSER_TEST_UTILS_INTERNAL_MAC_H_

#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"

namespace content {

class WebContents;

// Updates simulated mouse-button and drag-press state for
// `SimulateMouseEvent()` on macOS. `web_contents` must be non-null.
void UpdateSimulatedMousePressForDragForTesting(
    WebContents* web_contents,
    blink::WebInputEvent::Type type,
    blink::WebMouseEvent::Button button);

// Clears any simulated mouse-button and drag-press state set by
// `SimulateMouseEvent()` on macOS.
void ResetSimulatedMousePressForDragForTesting();

}  // namespace content

#endif  // CONTENT_TEST_BROWSER_TEST_UTILS_INTERNAL_MAC_H_
