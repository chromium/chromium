// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_INPUT_WEB_INPUT_EVENT_BUILDERS_MAC_H_
#define COMPONENTS_INPUT_WEB_INPUT_EVENT_BUILDERS_MAC_H_

#import <AppKit/AppKit.h>

#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/input/web_touch_event.h"

@class NSEvent;
@class NSView;

namespace input {

class COMPONENT_EXPORT(INPUT) WebKeyboardEventBuilder {
 public:
  static blink::WebKeyboardEvent Build(NSEvent* event);
};

class COMPONENT_EXPORT(INPUT) WebMouseEventBuilder {
 public:
  static blink::WebMouseEvent Build(
      NSEvent* event,
      NSView* view,
      blink::WebPointerProperties::PointerType pointerType =
          blink::WebPointerProperties::PointerType::kMouse,
      bool unacceleratedMovement = false);
};

class COMPONENT_EXPORT(INPUT) WebMouseWheelEventBuilder {
 public:
  static blink::WebMouseWheelEvent Build(NSEvent* event, NSView* view);
};

class COMPONENT_EXPORT(INPUT) WebGestureEventBuilder {
 public:
  static blink::WebGestureEvent Build(NSEvent*, NSView*);
};

class COMPONENT_EXPORT(INPUT) WebTouchEventBuilder {
 public:
  static blink::WebTouchEvent Build(NSEvent* event, NSView* view);
};

// Converts direct (touchscreen) NSTouches into a stream of WebTouchEvents for
// one view. NSTouch objects only live for a single event, so fingers are
// tracked by NSTouch.identity.
class COMPONENT_EXPORT(INPUT) MacDirectTouchEventBuilder {
 public:
  MacDirectTouchEventBuilder();
  MacDirectTouchEventBuilder(const MacDirectTouchEventBuilder&) = delete;
  MacDirectTouchEventBuilder& operator=(const MacDirectTouchEventBuilder&) =
      delete;
  ~MacDirectTouchEventBuilder();

  // Returns the WebTouchEvents for the touches in `touches` that are in
  // `phase` (NSTouchPhaseBegan, Moved or Ended). Other tracked touches in
  // `touches` only have their positions updated.
  std::vector<blink::WebTouchEvent> Build(NSEvent* event,
                                          NSSet<NSTouch*>* touches,
                                          NSView* view,
                                          NSTouchPhase phase);

  // Returns a kTouchCancel for all active touches, if there are any, and
  // clears all state.
  std::optional<blink::WebTouchEvent> CancelAllActiveTouches();

  bool HasActiveTouches() const;

 private:
  struct ActiveTouch {
    id<NSObject, NSCopying> __strong identity;
    blink::WebTouchPoint point;
  };

  ActiveTouch* FindActiveTouch(id<NSObject, NSCopying> identity);

  // Returns an event of `type` containing every active touch. Touches whose IDs
  // are in `changed_ids` get the state matching `type`; the rest are
  // stationary.
  blink::WebTouchEvent BuildEvent(blink::WebInputEvent::Type type,
                                  base::span<const int> changed_ids,
                                  int modifiers,
                                  base::TimeTicks timestamp) const;

  std::vector<ActiveTouch> active_touches_;
};

}  // namespace input

#endif  // COMPONENTS_INPUT_WEB_INPUT_EVENT_BUILDERS_MAC_H_
