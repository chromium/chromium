/*
 * Copyright (C) 2001 Peter Kelly (pmk@post.com)
 * Copyright (C) 2001 Tobias Anton (anton@stud.fbi.fh-darmstadt.de)
 * Copyright (C) 2006 Samuel Weinig (sam.weinig@gmail.com)
 * Copyright (C) 2003, 2005, 2006, 2008 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "third_party/blink/renderer/core/dom/events/event.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/dom/css_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatcher.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/dom/events/window_event_context.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/static_node_list.h"
#include "third_party/blink/renderer/core/event_interface_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/drag_event.h"
#include "third_party/blink/renderer/core/events/focus_event.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/events/pointer_event.h"
#include "third_party/blink/renderer/core/events/wheel_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/deprecation/deprecation.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/core/timing/worker_global_scope_performance.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"

namespace blink {

struct SameSizeAsEvent : public ScriptWrappable, public DOMOriginUtils {
  AtomicString type;
  probe::AsyncTaskContext async_task_context;
  base::TimeTicks platform_time_stamp;
  Member<void*> members[5];
  uint8_t flags_and_enums[4];
};

ASSERT_SIZE(Event, SameSizeAsEvent);

Event::Event() : Event(g_empty_atom, Bubbles::kNo, Cancelable::kNo) {
  was_initialized_ = false;
}

Event::Event(const AtomicString& event_type,
             Bubbles bubbles,
             Cancelable cancelable,
             base::TimeTicks platform_time_stamp)
    : Event(event_type,
            bubbles,
            cancelable,
            ComposedMode::kScoped,
            platform_time_stamp) {}

Event::Event(const AtomicString& event_type,
             Bubbles bubbles,
             Cancelable cancelable,
             ComposedMode composed_mode)
    : Event(event_type,
            bubbles,
            cancelable,
            composed_mode,
            base::TimeTicks::Now()) {}

Event::Event(const AtomicString& event_type,
             Bubbles bubbles,
             Cancelable cancelable,
             ComposedMode composed_mode,
             base::TimeTicks platform_time_stamp)
    : type_(event_type),
      platform_time_stamp_(platform_time_stamp),
      current_target_(nullptr),
      handling_passive_(PassiveMode::kNotPassiveDefault),
      event_phase_(Event::PhaseType::kNone),
      bubbles_(bubbles == Bubbles::kYes),
      cancelable_(cancelable == Cancelable::kYes),
      composed_(composed_mode == ComposedMode::kComposed),
      propagation_stopped_(false),
      immediate_propagation_stopped_(false),
      default_prevented_(false),
      default_handled_(false),
      was_initialized_(true),
      is_trusted_(false),
      prevent_default_called_on_uncancelable_event_(false),
      legacy_did_listeners_throw_flag_(false),
      fire_only_capture_listeners_at_target_(false),
      fire_only_non_capture_listeners_at_target_(false),
      copy_event_path_from_underlying_event_(false),
      is_in_dispatch_post_process_(false) {}

Event::Event(const AtomicString& event_type,
             const EventInit* initializer,
             base::TimeTicks platform_time_stamp)
    : Event(event_type,
            initializer->bubbles() ? Bubbles::kYes : Bubbles::kNo,
            initializer->cancelable() ? Cancelable::kYes : Cancelable::kNo,
            initializer->composed() ? ComposedMode::kComposed
                                    : ComposedMode::kScoped,
            platform_time_stamp) {}

Event::~Event() = default;

void Event::initEvent(const AtomicString& event_type_arg,
                      bool bubbles_arg,
                      bool cancelable_arg) {
  initEvent(event_type_arg, bubbles_arg, cancelable_arg, nullptr);
}

void Event::initEvent(const AtomicString& event_type_arg,
                      bool bubbles_arg,
                      bool cancelable_arg,
                      EventTarget* related_target) {
  if (IsBeingDispatched())
    return;

  was_initialized_ = true;
  propagation_stopped_ = false;
  immediate_propagation_stopped_ = false;
  default_prevented_ = false;
  is_trusted_ = false;
  prevent_default_called_on_uncancelable_event_ = false;

  type_ = event_type_arg;
  bubbles_ = bubbles_arg;
  cancelable_ = cancelable_arg;
}

bool Event::legacyReturnValue(ScriptState* script_state) const {
  bool return_value = !defaultPrevented();
  if (return_value) {
    UseCounter::Count(ExecutionContext::From(script_state),
                      WebFeature::kEventGetReturnValueTrue);
  } else {
    UseCounter::Count(ExecutionContext::From(script_state),
                      WebFeature::kEventGetReturnValueFalse);
  }
  return return_value;
}

void Event::setLegacyReturnValue(ScriptState* script_state, bool return_value) {
  if (return_value) {
    UseCounter::Count(ExecutionContext::From(script_state),
                      WebFeature::kEventSetReturnValueTrue);
    // Don't allow already prevented events to be reset.
    if (!defaultPrevented())
      default_prevented_ = false;
  } else {
    UseCounter::Count(ExecutionContext::From(script_state),
                      WebFeature::kEventSetReturnValueFalse);
    preventDefault();
  }
}

const AtomicString& Event::InterfaceName() const {
  return event_interface_names::kEvent;
}

bool Event::HasInterface(const AtomicString& name) const {
  return InterfaceName() == name;
}

bool Event::IsUIEvent() const {
  return false;
}

bool Event::IsMouseEvent() const {
  return false;
}

bool Event::IsFocusEvent() const {
  return false;
}

bool Event::IsKeyboardEvent() const {
  return false;
}

bool Event::IsTouchEvent() const {
  return false;
}

bool Event::IsGestureEvent() const {
  return false;
}

bool Event::IsWheelEvent() const {
  return false;
}

bool Event::IsPointerEvent() const {
  return false;
}

bool Event::IsInputEvent() const {
  return false;
}

bool Event::IsDragEvent() const {
  return false;
}

bool Event::IsCompositionEvent() const {
  return false;
}

bool Event::IsClipboardEvent() const {
  return false;
}

bool Event::IsBeforeTextInsertedEvent() const {
  DCHECK(!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled());
  return false;
}

bool Event::IsBeforeCreatePolicyEvent() const {
  return false;
}

bool Event::IsBeforeUnloadEvent() const {
  return false;
}

bool Event::IsErrorEvent() const {
  return false;
}

bool Event::IsPatchEvent() const {
  return false;
}

void Event::preventDefault() {
  if (handling_passive_ != PassiveMode::kNotPassive &&
      handling_passive_ != PassiveMode::kNotPassiveDefault) {

    const LocalDOMWindow* window =
        event_path_ ? event_path_->GetWindowEventContext().Window() : nullptr;
    if (window && handling_passive_ == PassiveMode::kPassive) {
      window->PrintErrorMessage(
          "Unable to preventDefault inside passive event listener invocation.");
    }
    return;
  }

  if (cancelable_)
    default_prevented_ = true;
  else
    prevent_default_called_on_uncancelable_event_ = true;
}

// static
EventTarget* Event::ResolvePseudoElementTarget(EventTarget* target) {
  // Pseudo-elements must not be exposed where an EventTarget is expected
  // (script-facing pseudo-elements use the CSSPseudoElement proxy, never the
  // internal PseudoElement node), but targets and relatedTargets can be
  // pseudo-elements while script can observe the event. For example, while
  // default event handlers run, `target_` is a pseudo-element with activation
  // behavior (see EventDispatcher::DispatchEventPostProcess()), and script run
  // from there (e.g. a DOMActivate listener) can read the target of an event
  // it kept. Also, the targets of coalesced and predicted pointer events are
  // set to the raw dispatch node. Expose the originating element instead, or
  // null if the pseudo-element is no longer connected (e.g. it has been
  // disposed).
  Node* node = target ? target->ToNode() : nullptr;
  if (auto* pseudo_element = DynamicTo<PseudoElement>(node)) {
    if (!pseudo_element->isConnected()) {
      return nullptr;
    }
    Element* originating_element =
        &pseudo_element->UltimateOriginatingElement();
    DCHECK(!originating_element->IsPseudoElement());
    return originating_element;
  }
  DCHECK(!node || !node->IsPseudoElement());
  return target;
}

// static
void Event::CheckNotPseudoElement(EventTarget* target) {
  if (!target) {
    return;
  }
  const Node* node = target->ToNode();
  CHECK(!node || !node->IsPseudoElement());
}

EventTarget* Event::target() const {
  return ResolvePseudoElementTarget(target_.Get());
}

EventTarget* Event::targetForBindings() const {
  // While default event handlers and activation behavior run, `target_` is the
  // raw dispatch node so that they can recognize it, and it is only retargeted
  // at the end of EventDispatcher::DispatchEventPostProcess(). Script can run
  // in between (e.g. a DOMActivate listener reading the target of a click
  // event it kept), so expose what that final step will set (the target
  // retargeted against the top of the event path, or null if that is in a
  // shadow tree), to never expose nodes in shadow trees, including user-agent
  // ones. A non-Node target means script dispatched this event to one from
  // there, and its listeners see it unchanged.
  if (is_in_dispatch_post_process_ && target_ && target_->ToNode()) {
    CHECK(RuntimeEnabledFeatures::
              RetargetEventTargetInDefaultEventHandlersEnabled());
    CHECK(HasEventPath());
    // The window event context can be missing only if a nested dispatch of
    // this event from there returned early before EnsureWindowEventContext()
    // (e.g. with an empty event path or an empty PointerEvent type).
    if (!event_path_->HasWindowEventContext()) {
      return nullptr;
    }
    return ResolvePseudoElementTarget(
        event_path_->GetWindowEventContext().Target());
  }
  return target();
}

void Event::SetTarget(EventTarget* target) {
  if (target_ == target)
    return;

  target_ = target;
  if (target_)
    ReceivedTarget();
}

void Event::ReceivedTarget() {}

Node* Event::Retarget(Node* node) const {
  if (!node) {
    return nullptr;
  }
  if (EventTarget* current_target = currentTarget()) {
    if (auto* current_target_node = current_target->ToNode()) {
      return &current_target_node->GetTreeScope().Retarget(*node);
    }
  }
  // retarget against the topmost TreeScope if there isn't a current target.
  return &node->GetDocument().Retarget(*node);
}

void Event::SetUnderlyingEvent(const Event* ue) {
  // Prohibit creation of a cycle -- just do nothing in that case.
  for (const Event* e = ue; e; e = e->UnderlyingEvent())
    if (e == this)
      return;
  underlying_event_ = ue;
}

void Event::InitEventPath(Node& node) {
  if (copy_event_path_from_underlying_event_) {
    event_path_ = underlying_event_->GetEventPath();
  } else if (!event_path_) {
    event_path_ = MakeGarbageCollected<EventPath>(node, this);
  } else {
    event_path_->InitializeWith(node, this);
  }
}

bool Event::IsFullyTrusted() const {
  const Event* event = this;
  while (event) {
    if (!event->isTrusted()) {
      return false;
    }
    event = event->UnderlyingEvent();
  }
  return true;
}

void Event::SetHandlingPassive(PassiveMode mode) {
  handling_passive_ = mode;
}

HeapVector<Member<EventTarget>> Event::composedPath(
    ScriptState* script_state) const {
  if (!current_target_) {
    DCHECK_EQ(Event::PhaseType::kNone, event_phase_);
    if (!event_path_) {
      // Before dispatching the event
      return HeapVector<Member<EventTarget>>();
    }
    DCHECK(!event_path_->IsEmpty());
    // After dispatching the event
    return HeapVector<Member<EventTarget>>();
  }

  if (Node* node = current_target_->ToNode()) {
    DCHECK(event_path_);
    for (auto& context : event_path_->NodeEventContexts()) {
      if (node == context.GetNode()) {
        return HeapVector<Member<EventTarget>>(
            context.GetTreeScopeEventContext().EnsureEventPath(*event_path_));
      }
    }
    NOTREACHED();
  }
  LocalDOMWindow* window = current_target_->ToLocalDOMWindow();
  if (window && event_path_ && !event_path_->IsEmpty()) {
    return HeapVector<Member<EventTarget>>(event_path_->TopNodeEventContext()
                                               .GetTreeScopeEventContext()
                                               .EnsureEventPath(*event_path_));
  }

  if (RuntimeEnabledFeatures::ComposedPathReturnTargetBeingDispatchedEnabled()
          ? IsBeingDispatched()
          : !!window) {
    return HeapVector<Member<EventTarget>>(1, current_target_);
  }

  return HeapVector<Member<EventTarget>>();
}

EventTarget* Event::currentTarget() const {
  if (!current_target_)
    return nullptr;
  if (auto* curr_svg_element =
          DynamicTo<SVGElement>(current_target_->ToNode())) {
    if (SVGElement* svg_element = curr_svg_element->CorrespondingElement())
      return svg_element;
  }
  return current_target_.Get();
}

double Event::timeStamp(ScriptState* script_state) const {
  if (!script_state) {
    return 0;
  }

  if (auto* window = LocalDOMWindow::From(script_state)) {
    Performance* performance = DOMWindowPerformance::performance(*window);
    return performance->MonotonicTimeToDOMHighResTimeStamp(
        platform_time_stamp_);
  } else if (auto* worker = DynamicTo<WorkerGlobalScope>(
                 ExecutionContext::From(script_state))) {
    Performance* performance =
        WorkerGlobalScopePerformance::performance(*worker);
    return performance->MonotonicTimeToDOMHighResTimeStamp(
        platform_time_stamp_);
  }

  return 0;
}

void Event::setCancelBubble(ScriptState* script_state, bool cancel) {
  if (cancel)
    propagation_stopped_ = true;
}

DispatchEventResult Event::DispatchEvent(EventDispatcher& dispatcher) {
  return dispatcher.Dispatch();
}

void Event::SetPseudoElementTarget(PseudoElement* pseudo_element_target) {
  if (!RuntimeEnabledFeatures::CSSPseudoElementInterfaceEnabled()) {
    return;
  }
  pseudo_element_target_ = CSSPseudoElement::From(pseudo_element_target);
}

void Event::Trace(Visitor* visitor) const {
  visitor->Trace(current_target_);
  visitor->Trace(target_);
  visitor->Trace(pseudo_element_target_);
  visitor->Trace(underlying_event_);
  visitor->Trace(event_path_);
  ScriptWrappable::Trace(visitor);
}

CSSPseudoElement* Event::pseudoTarget() const {
  if (!RuntimeEnabledFeatures::CSSPseudoElementInterfaceEnabled()) {
    return nullptr;
  }
  if (!pseudo_element_target_ || !current_target_) {
    return nullptr;
  }

  // Boundary events like mouseover/mouseout/pointerover/pointerout and
  // related enter/leave events do not currently define a pseudoTarget.
  // Return null for those event types.
  if (IsMouseEvent() || IsPointerEvent()) {
    if (type() == event_type_names::kMouseover ||
        type() == event_type_names::kMouseout ||
        type() == event_type_names::kMouseenter ||
        type() == event_type_names::kMouseleave ||
        type() == event_type_names::kPointerover ||
        type() == event_type_names::kPointerout ||
        type() == event_type_names::kPointerenter ||
        type() == event_type_names::kPointerleave) {
      return nullptr;
    }
  }

  Element* originating_element = pseudo_element_target_->element();
  // `RawTarget()` gets retargeted when events bubble out of the current shadow
  // root. We shouldn't reveal the `PseudoElement` in this case.
  if (originating_element && RawTarget() == originating_element) {
    return pseudo_element_target_.Get();
  }
  return nullptr;
}

}  // namespace blink
