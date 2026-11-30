// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_invalid.h"

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/compositor_animations.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/wtf/static_constructors.h"

namespace blink {

using InvalidInstanceMap = GCedHeapHashMap<SpecificCompositingDecision,
                                           Member<CompositorKeyframeInvalid>>;

CompositorKeyframeInvalid* CompositorKeyframeInvalid::From(
    SpecificCompositingDecision reason,
    const PropertyHandle& handle,
    const CSSValue* value) {
  bool details_needed_for_tracing =
      TRACE_EVENT_CATEGORY_ENABLED(Animation::AnimationTraceCategories());
  // compositor_animations only needs the reason. If tracing is disabled, we
  // skip creating the extra details to save memory.
  if (!details_needed_for_tracing) {
    static base::NoDestructor<Persistent<InvalidInstanceMap>> instances(
        MakeGarbageCollected<InvalidInstanceMap>());
    auto entry = (*instances)->find(reason);
    if (entry != (*instances)->end()) {
      return entry->value;
    }

    CompositorKeyframeInvalid* invalid =
        MakeGarbageCollected<CompositorKeyframeInvalid>(reason);
    (*instances)->insert(reason, invalid);
    return invalid;
  }

  return MakeGarbageCollected<CompositorKeyframeInvalidWithDetail>(
      SpecificCompositingDecisionDetail(
          reason, handle,
          value ? std::make_optional(value->CssText()) : std::nullopt));
}

void CompositorKeyframeInvalid::AddToDecisionState(
    AnimationCompositingDecisionState& state) const {
  state.disposition |=
      CompositorAnimations::FromSpecificCompositingDecision(reason_);
  if (state.specific_reasons && this->HasDecisionDetail()) {
    state.specific_reasons->AddDecision(
        To<CompositorKeyframeInvalidWithDetail>(*this).Detail());
  }
}

}  // namespace blink
