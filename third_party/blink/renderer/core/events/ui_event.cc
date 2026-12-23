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

#include "third_party/blink/renderer/core/events/ui_event.h"

#include "base/check.h"
#include "third_party/blink/renderer/bindings/core/v8/binding_security.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/event_interface_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/input/input_device_capabilities.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

UIEvent::UIEvent() : detail_(0) {}

UIEvent::UIEvent(const AtomicString& event_type,
                 Bubbles bubbles,
                 Cancelable cancelable,
                 ComposedMode composed_mode,
                 base::TimeTicks platform_time_stamp,
                 AbstractView* view_arg,
                 int detail_arg,
                 InputDeviceCapabilities* source_capabilities_arg)
    : Event(event_type,
            bubbles,
            cancelable,
            composed_mode,
            platform_time_stamp),
      view_(view_arg),
      detail_(detail_arg),
      source_capabilities_(source_capabilities_arg) {}

UIEvent::UIEvent(const AtomicString& event_type,
                 const UIEventInit* initializer,
                 base::TimeTicks platform_time_stamp)
    : Event(event_type, initializer, platform_time_stamp),
      view_(initializer->view()),
      detail_(initializer->detail()),
      source_capabilities_(initializer->sourceCapabilities()) {}

UIEvent::~UIEvent() = default;

void UIEvent::initUIEvent(ScriptState* script_state,
                          const AtomicString& type_arg,
                          bool bubbles_arg,
                          bool cancelable_arg,
                          AbstractView* view_arg,
                          int detail_arg) {
  InitUIEventInternal(type_arg, bubbles_arg, cancelable_arg, nullptr, view_arg,
                      detail_arg, nullptr, script_state);
}

void UIEvent::InitUIEventInternal(
    const AtomicString& type_arg,
    bool bubbles_arg,
    bool cancelable_arg,
    EventTarget* related_target,
    AbstractView* view_arg,
    int detail_arg,
    InputDeviceCapabilities* source_capabilities_arg,
    const ScriptState* script_state) {
  if (IsBeingDispatched())
    return;

  initEvent(type_arg, bubbles_arg, cancelable_arg, related_target);

  view_ = view_arg;
  detail_ = detail_arg;
  source_capabilities_ = source_capabilities_arg;

  if (!RuntimeEnabledFeatures::IgnoreCrossOriginViewInMouseEventEnabled()) {
    script_state_from_init_ = nullptr;
    return;
  }

  script_state_from_init_ = script_state;
  if (script_state) {
    // Defense in depth for cross-realm calls (e.g., a retained initUIEvent or
    // initMouseEvent method called after a document.domain change): the
    // entered realm will no longer be on the V8 stack if Blink later derives
    // another event from this one, so record the entered ScriptState if it
    // cannot access `view_arg`.
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::HandleScope handle_scope(isolate);
    if (v8::Local<v8::Context> entered_context =
            isolate->GetEnteredOrMicrotaskContext();
        !entered_context.IsEmpty()) {
      if (const auto* entered_script_state =
              ScriptState::MaybeFrom(isolate, entered_context);
          entered_script_state && entered_script_state != script_state) {
        const LocalDOMWindow* entered_window =
            ToLocalDOMWindow(entered_script_state);
        const auto* target_window = DynamicTo<LocalDOMWindow>(view_arg);
        if (entered_window && target_window &&
            entered_window != target_window &&
            !BindingSecurity::ShouldAllowAccessTo(entered_window,
                                                  target_window)) {
          script_state_from_init_ = entered_script_state;
        }
      }
    }
  }
}

bool UIEvent::IsUIEvent() const {
  return true;
}

const AtomicString& UIEvent::InterfaceName() const {
  return event_interface_names::kUIEvent;
}

unsigned UIEvent::which() const {
  return 0;
}

void UIEvent::Trace(Visitor* visitor) const {
  visitor->Trace(view_);
  visitor->Trace(source_capabilities_);
  visitor->Trace(script_state_from_init_);
  Event::Trace(visitor);
}

void UIEvent::ClearCrossOriginRelatedTarget(const Node& target) {
  if (!RuntimeEnabledFeatures::ClearCrossOriginRelatedTargetEnabled() ||
      !isTrusted()) {
    return;
  }
  EventTarget* related_target = relatedTarget();
  if (!related_target) {
    return;
  }
  const ExecutionContext* target_context = target.GetExecutionContext();
  const ExecutionContext* related_context =
      related_target->GetExecutionContext();
  // Normally we should expect the target and related target to be in the same
  // document.  However, it's possible that one of them has moved since we
  // prepared to dispatch the event.  However, any such moving must have been
  // within the same origin.
  if (target_context && related_context) {
    if (target_context != related_context) {
      const SecurityOrigin* target_origin = target_context->GetSecurityOrigin();
      const SecurityOrigin* related_origin =
          related_context->GetSecurityOrigin();
      if (!target_origin->CanAccess(related_origin)) {
        SetRelatedTarget(nullptr);
      }
    }
  } else {
    // If either context is null, allow only if they are both Nodes in the same
    // document.
    const Node* related_node = related_target->ToNode();
    if (!related_node ||
        &target.GetDocument() != &related_node->GetDocument()) {
      SetRelatedTarget(nullptr);
    }
  }
}

}  // namespace blink
