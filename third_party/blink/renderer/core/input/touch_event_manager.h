// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_TOUCH_EVENT_MANAGER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_TOUCH_EVENT_MANAGER_H_

#include <optional>

#include "third_party/blink/public/common/input/web_coalesced_input_event.h"
#include "third_party/blink/public/common/input/web_pointer_event.h"
#include "third_party/blink/public/common/input/web_touch_event.h"
#include "third_party/blink/public/platform/web_input_event_result.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/events/pointer_event_factory.h"
#include "third_party/blink/renderer/core/input/event_handling_util.h"
#include "third_party/blink/renderer/platform/graphics/touch_action.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class Document;
class Element;
class LocalFrame;
class Touch;
class TouchList;

// This class takes care of dispatching all touch events and
// maintaining related states.
class CORE_EXPORT TouchEventManager final
    : public GarbageCollected<TouchEventManager> {
 public:

  explicit TouchEventManager(LocalFrame&);
  TouchEventManager(const TouchEventManager&) = delete;
  TouchEventManager& operator=(const TouchEventManager&) = delete;

  void Trace(Visitor*) const;

  void HandleTouchPoint(const WebPointerEvent&,
                        const Vector<WebPointerEvent>&,
                        const event_handling_util::PointerEventTarget&);

  WebInputEventResult FlushEvents();

  // Resets the internal state of this object.
  void Clear();
  void HandlePseudoElementRemoval(PseudoElement&);

  // Returns whether there is any touch on the screen.
  bool IsAnyTouchActive() const;

  // Returns the target node after performing additional hit-test for individual
  // touch-points if needed.
  //
  // Individual touch-points are hit-tested at PointerEventManager. For any
  // touch-points after the first one in a multi-touch scenario,
  // PointerEventManager should hit-test again against TouchEventManager's
  // |touch_sequence_document_| if the target set by PointerEventManager was
  // either null or not in |touch_sequence_document_|.
  Node* GetTouchPointerNode(
      const WebPointerEvent& event,
      const event_handling_util::PointerEventTarget& pointer_event_target);

  // Updates attributes of the touch point in |touch_points_attributes_| map.
  void UpdateTouchAttributeMapsForPointerDown(
      const WebPointerEvent&,
      Node* touch_node,
      TouchAction effective_touch_action);

  // Return the touch down element of current touch sequence.
  Element* CurrentTouchDownElement();

 private:
  // Class represending one touch point event with its coalesced events and
  // related attributes.
  class TouchPointAttributes final
      : public GarbageCollected<TouchPointAttributes> {
   public:
    void Trace(Visitor* visitor) const {
      visitor->Trace(target_);
      visitor->Trace(shadow_hosts_);
    }

    TouchPointAttributes() = default;
    explicit TouchPointAttributes(WebPointerEvent event)
        : event_(event), stale_(false) {}

    // Last state of the touch point.
    WebPointerEvent event_;
    // The list of coalesced events of the touch point represented by this class
    // if there is any. Note that at the end of each frame this list gets
    // cleared and the touch point |stale_| flag will be true for the next frame
    // unless more new events arrives for this touch point.
    Vector<WebPointerEvent> coalesced_events_;
    Member<Node> target_;  // The target of each active touch point.
    // Ancestor shadow hosts of |target_| at pointerdown time, ordered from
    // innermost to outermost. Empty if |target_| did not start in a shadow
    // tree. Used to ensure nodes removed from a shadow tree (and re-scoped to
    // Document) are never exposed to outer tree scopes.
    HeapVector<Member<Element>> shadow_hosts_;
    bool stale_;
  };

  static void RecordShadowHosts(TouchPointAttributes*);
  static Node* ResolveValidTarget(const TouchPointAttributes*);

  // Checks recorded shadow-host boundaries in |point_attr->shadow_hosts_|
  // (ordered innermost to outermost) from outermost down to |min_host_index|
  // (inclusive), returning the outermost host whose recorded inner node no
  // longer belongs to it. |point_attr| must be non-null. |start_node| is not
  // traversed; it is returned as the fallback when no checked boundary is
  // violated (or |min_host_index| is out of range) and may be nullptr, in which
  // case nullptr is returned.
  static Node* ResolveValidTarget(const TouchPointAttributes* point_attr,
                                  Node* start_node,
                                  wtf_size_t min_host_index);

  // Re-validates a queued dispatch target against active touches in
  // |touch_attribute_map_| after an earlier dispatch in the same flush. Prefers
  // an exact |target_| match; otherwise, if |target_node| appears in a touch's
  // |shadow_hosts_|, checks only strictly outer hosts to avoid retargeting
  // inward to a shadow child. |target_node| may be nullptr (returns nullptr)
  // and is returned unchanged if unmatched or still valid.
  Node* RevalidateDispatchTarget(Node* target_node) const;

  TouchList* SanitizeTouchListForDispatch(TouchList*) const;

  WebCoalescedInputEvent GenerateWebCoalescedInputEvent();
  Touch* CreateDomTouch(const TouchPointAttributes*, bool* known_target);
  void AllTouchesReleasedCleanup();

  // This is triggered either by VSync signal to send one touch event per frame
  // accumulating all move events or by discrete events pointerdown/up/cancel.
  WebInputEventResult DispatchTouchEventFromAccumulatdTouchPoints();

  // Used only if |should_enforce_vertical_scroll_| is set.
  WebInputEventResult EnsureVerticalScrollIsPossible(WebInputEventResult);

  // NOTE: If adding a new field to this class please ensure that it is
  // cleared in |TouchEventManager::clear()|.

  const Member<LocalFrame> frame_;

  // The attributes of each active touch point indexed by the touch ID.
  using TouchAttributeMap = HeapHashMap<int,
                                        Member<TouchPointAttributes>,
                                        IntWithZeroKeyHashTraits<int>>;
  TouchAttributeMap touch_attribute_map_;

  // If set, the document of the active touch sequence. Unset if no touch
  // sequence active.
  Member<Document> touch_sequence_document_;

  bool suppressing_touchmoves_within_slop_;

  // This is used to created a consistent sequence of coalesced events compared
  // to the last frame.
  WebTouchEvent last_coalesced_touch_event_;

  // The current touch action, computed on each touch start and is
  // a union of all touches. Reset when all touches are released.
  TouchAction current_touch_action_;

  // TODO(ekaramad): Send the update after 'touchmove' to make sure we are only
  // enforcing vertical scroll.
  // When true, the current touch sequence should be handled such that vertical
  // scrolling is always possible. To this end, the output of event handlers for
  // 'touchstart' and 'touchmove' is overwritten to not handled so that
  // scrolling cannot be blocked. However, to ensure only vertical scrolling is
  // possible, the update for effective 'touch-action' is postponed to after
  // handling 'touchstart' handlers and potentially overwritten to 'pan-y' so
  // that only horizontal scrolling is blocked.
  bool should_enforce_vertical_scroll_ = false;
  // When set to a value, the effective touch-action is sent to the browser
  // after all 'touchstart' handlers have been invoked. This is used by
  // permissions policy to enforce specific directions of scroll in spite of
  // scroll-blocking events being prevent defaulted. When multiple pointer down
  // events occur during the same touch sequence, the value of effective touch
  // action which is sent to the browser after handling each dispatched
  // 'touchstart' is the intersection of all the previously calculated effective
  // touch action values during the sequence.
  //
  // TODO(https://crbug.com/844493): This seems incomplete code, should be
  // removed.
  std::optional<TouchAction> delayed_effective_touch_action_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_TOUCH_EVENT_MANAGER_H_
