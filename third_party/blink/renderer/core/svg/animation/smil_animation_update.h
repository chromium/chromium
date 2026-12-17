// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SVG_ANIMATION_SMIL_ANIMATION_UPDATE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SVG_ANIMATION_SMIL_ANIMATION_UPDATE_H_

#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

class SVGElement;
struct SMILAnimationValue;

// An update for a <target, {attribute, property, ...}> tuple. Produced by
// CreateAnimationUpdate() and updated by SMILAnimationSandwich.
class SmilAnimationUpdate : public GarbageCollected<SmilAnimationUpdate> {
 public:
  virtual ~SmilAnimationUpdate() = default;

  virtual void SetAnimationValue(const SMILAnimationValue&) = 0;
  virtual bool Apply(SVGElement& target) const = 0;
  virtual void Trace(Visitor* visitor) const {}
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SVG_ANIMATION_SMIL_ANIMATION_UPDATE_H_
