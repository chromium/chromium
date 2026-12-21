// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/events/interest_event.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_interest_event_init.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatcher.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

InterestEvent::InterestEvent(const AtomicString& type,
                             const InterestEventInit* initializer)
    : Event(type, initializer) {
  if (initializer->hasSource()) {
    if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
      source_.Set(initializer->source());
    } else {
      source_.SetRaw(initializer->source());
    }
    related_target_ = initializer->source();
  }
}

InterestEvent::InterestEvent(const AtomicString& type,
                             Element* source,
                             Event::Cancelable cancelable)
    : Event(type,
            Bubbles::kNo,
            cancelable,
            RuntimeEnabledFeatures::InterestEventsNonComposedEnabled()
                ? ComposedMode::kScoped
                : ComposedMode::kComposed),
      related_target_(source) {
  if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
    source_.Set(source);
  } else {
    source_.SetRaw(source);
  }
}

Element* InterestEvent::source() const {
  if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
    return DynamicTo<Element>(source_.Get(*this));
  }
  return DynamicTo<Element>(Retarget(source_.Raw()));
}

DispatchEventResult InterestEvent::DispatchEvent(EventDispatcher& dispatcher) {
  GetEventPath().AdjustForReferenceTarget(dispatcher.GetNode(),
                                          relatedTarget());
  return dispatcher.Dispatch();
}

void InterestEvent::Trace(Visitor* visitor) const {
  visitor->Trace(source_);
  visitor->Trace(related_target_);
  Event::Trace(visitor);
}

}  // namespace blink
