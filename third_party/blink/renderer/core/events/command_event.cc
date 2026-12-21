// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/events/command_event.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_command_event_init.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatcher.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

CommandEvent::CommandEvent(const AtomicString& type,
                         const CommandEventInit* initializer)
    : Event(type, initializer) {
  if (initializer->hasSource()) {
    SetSource(initializer->source());
    related_target_ = initializer->source();
  }

  if (initializer->hasCommand()) {
    command_ = initializer->command();
  }
}

CommandEvent::CommandEvent(const AtomicString& type,
                           const String& command,
                           Element* source)
    : Event(type, Bubbles::kNo, Cancelable::kYes, ComposedMode::kScoped),
      related_target_(source) {
  SetSource(source);
  command_ = command;
}

Element* CommandEvent::source() const {
  if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
    return DynamicTo<Element>(source_.Get(*this));
  }
  return DynamicTo<Element>(Retarget(source_.Raw()));
}

void CommandEvent::SetSource(Element* source) {
  if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
    source_.Set(source);
  } else {
    source_.SetRaw(source);
  }
}

DispatchEventResult CommandEvent::DispatchEvent(EventDispatcher& dispatcher) {
  GetEventPath().AdjustForReferenceTarget(dispatcher.GetNode(),
                                          relatedTarget());
  return dispatcher.Dispatch();
}

void CommandEvent::Trace(Visitor* visitor) const {
  visitor->Trace(source_);
  visitor->Trace(related_target_);
  Event::Trace(visitor);
}

}  // namespace blink
