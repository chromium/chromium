// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_MOUSE_EVENT_MANAGER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_MOUSE_EVENT_MANAGER_H_

#include <optional>

#include "base/feature_list.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/input/pointer_id.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/platform/web_input_event_result.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/events/pointer_event_factory.h"
#include "third_party/blink/renderer/core/input/boundary_event_dispatcher.h"
#include "third_party/blink/renderer/core/page/event_with_hit_test_results.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-blink-forward.h"

namespace blink {

class ContainerNode;
class DragData;
class DragState;
class DataTransfer;
class Element;
class HitTestResult;
class InputDeviceCapabilities;
class LocalFrame;
class ScrollManager;

enum class DataTransferAccessPolicy;

// Kill switch for creating a fresh, short-lived DataTransfer per drag event
// instead of sharing a single DataTransfer across events or frames.
// TODO(crbug.com/578669762): Remove once rolled out.
CORE_EXPORT BASE_DECLARE_FEATURE(kPerEventDragDataTransfer);

// Result of dispatching a drag target event
// (dragenter/dragover/dragleave/drop). `drop_operation` is std::nullopt when no
// dropEffect was initialized (or dispatch was skipped), and holds the chosen
// DragOperation (including kNone) otherwise.
struct DragTargetResponse {
  WebInputEventResult result = WebInputEventResult::kNotHandled;
  std::optional<ui::mojom::blink::DragOperation> drop_operation;
};

enum class DragHandlingResult {
  // The event was not handled and callers should try to use the mouse event for
  // something else.
  kNotHandled,
  // The drag attempt event was handled, but a drag was not started. For
  // example, if `event.preventDefault()` was called on drag start.
  kHandledDragNotStarted,
  // The drag attempt successfully initiated a drag.
  kHandledDragStarted,
};

// This class takes care of dispatching all mouse events and keeps track of
// positions and states of mouse.
class CORE_EXPORT MouseEventManager final
    : public GarbageCollected<MouseEventManager> {
 public:
  MouseEventManager(LocalFrame&, ScrollManager&);
  MouseEventManager(const MouseEventManager&) = delete;
  MouseEventManager& operator=(const MouseEventManager&) = delete;
  void Trace(Visitor*) const;

  // Returns the DOM event that was dispatched plus the result of dispatch.
  // `pointer_down_target` and `pointer_up_target` are passed to the popover
  // light dismiss and dialog light dismiss algorithms if the event is a click
  // event.
  std::pair<MouseEvent*, WebInputEventResult> DispatchMouseEvent(
      EventTarget*,
      const AtomicString&,
      const WebMouseEvent&,
      const gfx::PointF* last_position,
      EventTarget* related_target,
      bool check_for_listener = false,
      const PointerId& pointer_id = PointerEventFactory::kInvalidId,
      const String& pointer_type = g_empty_string,
      PointerEventFactory::PointerTarget* pointer_down_target = nullptr,
      PointerEventFactory::PointerTarget* pointer_up_target = nullptr);

  WebInputEventResult SetElementUnderMouseAndDispatchMouseEvent(
      Element* target_element,
      const AtomicString& event_type,
      const WebMouseEvent&,
      PointerEventFactory::PointerTarget* pointer_down_target = nullptr,
      PointerEventFactory::PointerTarget* pointer_up_target = nullptr);

  WebInputEventResult DispatchMouseClickIfNeeded(
      Element* mouse_release_target,
      Element* captured_click_target,
      const WebMouseEvent& mouse_event,
      const PointerId& pointer_id,
      const String& pointer_type,
      PointerEventFactory::PointerTarget* pointer_down_target,
      PointerEventFactory::PointerTarget* pointer_up_target);

  WebInputEventResult DispatchDragSrcEvent(
      const AtomicString& event_type,
      const WebMouseEvent&,
      std::optional<ui::mojom::blink::DragOperation> operation = std::nullopt);
  DragTargetResponse DispatchDragEvent(
      const AtomicString& event_type,
      Node* target,
      Node* related_target,
      const WebMouseEvent&,
      const DragData&,
      DataTransferAccessPolicy,
      std::optional<ui::mojom::blink::DragOperation> initial_drop_operation,
      DataTransfer* legacy_data_transfer);

  // Resets the internal state of this object.
  void Clear();

  void NodeChildrenWillBeRemoved(ContainerNode&);
  void NodeWillBeRemoved(Node&);
  void HandlePseudoElementRemoval(PseudoElement&);

  void SendBoundaryEvents(Element* exited_target,
                          bool original_exited_target_removed,
                          Element* entered_target,
                          const WebMouseEvent&);

  void SetElementUnderMouse(Element*,
                            const WebMouseEvent&);

  WebInputEventResult HandleMouseFocus(
      const HitTestResult&,
      InputDeviceCapabilities* source_capabilities);

  void SetLastKnownMousePosition(const WebMouseEvent&);
  void SetLastMousePositionAsUnknown();

  DragHandlingResult HandleDragDropIfPossible(
      const GestureEventWithHitTestResults&,
      PointerId pointer_id);

  WebInputEventResult HandleMouseDraggedEvent(
      const MouseEventWithHitTestResults&);
  WebInputEventResult HandleMousePressEvent(
      const MouseEventWithHitTestResults&);
  WebInputEventResult HandleMouseReleaseEvent(
      const MouseEventWithHitTestResults&);

  DragState& GetDragState();

  void FocusDocumentView();

  // Resets the state that indicates the next events could cause a drag. It is
  // called when we realize the next events should not cause drag based on the
  // drag heuristics.
  void ClearDragHeuristicState();

  void DragSourceEndedAt(const std::optional<WebMouseEvent>&,
                         ui::mojom::blink::DragOperation);

  void UpdateSelectionForMouseDrag();

  void HandleMousePressEventUpdateStates(const WebMouseEvent&);
  void HandleMouseReleaseEventUpdateStates();

  // Returns whether pan is handled and resets the state on release.
  bool HandleSvgPanIfNeeded(bool is_release_event);

  void InvalidateClick();

  // TODO: These functions ideally should be private but the code needs more
  // refactoring to be able to remove the dependency from EventHandler.
  Element* GetElementUnderMouse();
  bool IsMousePositionUnknown();
  gfx::PointF LastKnownMousePositionInViewport();
  gfx::PointF LastKnownMouseScreenPosition();

  bool MousePressed();
  void ReleaseMousePress();

  void SetMouseDownMayStartAutoscroll() {
    mouse_down_may_start_autoscroll_ = true;
  }

  // TODO(crbug.com/40870245): Do we even need `mouse_press_node_` when we have
  // `mouse_down_element_`?  The "node" version is used only in one place
  // (`ScrollManager::LogicalScroll`) which could never see a non-element node,
  // right?
  Node* MousePressNode();
  void SetMousePressNode(Node*);

  void SetMouseDownElement(Element*);
  void SetClickCount(int);

  bool MouseDownMayStartDrag();

  void RecomputeMouseHoverStateIfNeeded();

  void MarkHoverStateDirty();
  void ReportDragEnd();

 private:
  class MouseEventBoundaryEventDispatcher : public BoundaryEventDispatcher {
   public:
    MouseEventBoundaryEventDispatcher(MouseEventManager*, const WebMouseEvent*);
    MouseEventBoundaryEventDispatcher(
        const MouseEventBoundaryEventDispatcher&) = delete;
    MouseEventBoundaryEventDispatcher& operator=(
        const MouseEventBoundaryEventDispatcher&) = delete;

   protected:
    void Dispatch(EventTarget*,
                  EventTarget* related_target,
                  const AtomicString&,
                  bool check_for_listener) override;

   private:
    MouseEventManager* mouse_event_manager_;
    const WebMouseEvent* web_mouse_event_;
  };

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(DragAndDropToolType)
  enum class DragAndDropToolType {
    kUnknown = 0,
    kMouse,
    kFinger,
    kStylusViaGesture,
    kStylusViaButton,
    kMaxValue = kStylusViaButton,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/event/enums.xml:DragAndDropToolType)

  // Root-frame coordinates preserve the legacy content-space threshold when
  // DragThresholdRequiresMouseMovement is disabled; screen coordinates measure
  // movement in DIPs when enabled, without counting content or window movement
  // as pointer movement.
  bool DragThresholdExceeded(const gfx::Point& drag_location_in_root_frame,
                             const gfx::PointF& drag_location_in_screen) const;
  DragHandlingResult HandleDrag(const MouseEventWithHitTestResults&,
                                DragAndDropToolType);
  bool TryStartDrag(const MouseEventWithHitTestResults&);
  void ClearDragDataTransfer();
  DataTransfer* CreateDraggingDataTransfer() const;
  WebInputEventResult DispatchDragEventWithDataTransfer(
      const AtomicString& event_type,
      Node* target,
      Node* related_target,
      const WebMouseEvent&,
      DataTransfer*);

  void HandleRemoveSubtree(Node&, bool include_root);
  void ResetDragSource();
  bool HoverStateDirty();

  // NOTE: If adding a new field to this class please ensure that it is
  // cleared in |MouseEventManager::clear()| and updated in
  // |MouseEventManager::HandlePseudoElementRemoval()| if it's a target.

  const Member<LocalFrame> frame_;
  Member<ScrollManager> scroll_manager_;

  // The effective position of the mouse pointer.
  // See
  // https://w3c.github.io/pointerevents/#dfn-tracking-the-effective-position-of-the-legacy-mouse-pointer.
  Member<Element> element_under_mouse_;

  // See `PointerEventManager::original_element_under_pointer_removed_`.
  bool original_element_under_mouse_removed_ = false;

  // The last mouse movement position this frame has seen in viewport
  // coordinates.
  PhysicalOffset last_known_mouse_position_in_root_frame_;
  gfx::PointF last_known_mouse_position_;
  gfx::PointF last_known_mouse_screen_position_;

  unsigned is_mouse_position_unknown_ : 1;
  // Current button-press state for mouse/mouse-like-stylus.
  // TODO(crbug.com/563676): Buggy for chorded buttons.
  unsigned mouse_pressed_ : 1;

  unsigned mouse_down_may_start_autoscroll_ : 1;
  unsigned svg_pan_ : 1;
  unsigned mouse_down_may_start_drag_ : 1;

  // Tracks the element that received the last mousedown event. For
  // hit-testable pseudos, this is the pseudo itself. Cleared on mouseup.
  Member<Element> mousedown_element_;
  Member<Node> mouse_press_node_;

  int click_count_ = 0;

  gfx::Point mouse_down_pos_;
  base::TimeTicks mouse_down_timestamp_;
  WebMouseEvent mouse_down_;

  PhysicalOffset drag_start_pos_in_root_frame_;
  // This indicates that whether we should update the hover at each begin
  // frame. This is set to be true after the compositor or main thread scroll
  // ends, and at each begin frame, we will dispatch a fake mouse move event to
  // update hover when this is true.
  bool hover_state_dirty_ = false;
  DragAndDropToolType drag_initiator_ = DragAndDropToolType::kUnknown;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INPUT_MOUSE_EVENT_MANAGER_H_
