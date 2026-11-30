// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_ANIMATION_CSS_COMPOSITOR_KEYFRAME_INVALID_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_ANIMATION_CSS_COMPOSITOR_KEYFRAME_INVALID_H_

#include "third_party/blink/renderer/core/animation/compositing/specific_compositing_decision.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_value.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

struct AnimationCompositingDecisionState;

class CORE_EXPORT CompositorKeyframeInvalid : public CompositorKeyframeValue {
 public:
  explicit CompositorKeyframeInvalid(SpecificCompositingDecision reason)
      : reason_(reason) {}
  ~CompositorKeyframeInvalid() override = default;

  static CompositorKeyframeInvalid* From(SpecificCompositingDecision reason,
                                         const PropertyHandle& handle,
                                         const CSSValue* value = nullptr);

  SpecificCompositingDecision GetInvalidReason() const { return reason_; }

  void AddToDecisionState(AnimationCompositingDecisionState&) const;

 protected:
  Type GetType() const override { return Type::kInvalid; }
  const SpecificCompositingDecision reason_;
};

template <>
struct DowncastTraits<CompositorKeyframeInvalid> {
  static bool AllowFrom(const CompositorKeyframeValue& value) {
    return !value.IsValid();
  }
};

// Details are in a subclass to avoid excess object creation when tracing is
// off.
class CompositorKeyframeInvalidWithDetail final
    : public CompositorKeyframeInvalid {
 public:
  explicit CompositorKeyframeInvalidWithDetail(
      SpecificCompositingDecisionDetail detail)
      : CompositorKeyframeInvalid(detail.type), detail_(std::move(detail)) {}

  ~CompositorKeyframeInvalidWithDetail() override = default;

  const SpecificCompositingDecisionDetail& Detail() const { return detail_; }

 protected:
  Type GetType() const override { return Type::kInvalidWithDetail; }
  SpecificCompositingDecisionDetail detail_;
};

template <>
struct DowncastTraits<CompositorKeyframeInvalidWithDetail> {
  static bool AllowFrom(const CompositorKeyframeValue& value) {
    return value.HasDecisionDetail();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_ANIMATION_CSS_COMPOSITOR_KEYFRAME_INVALID_H_
