// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/svg/animation/element_smil_animations.h"

#include "third_party/blink/renderer/core/svg/animation/smil_animation_sandwich.h"
#include "third_party/blink/renderer/core/svg/animation/smil_animation_update.h"
#include "third_party/blink/renderer/core/svg/svg_animation_element.h"

namespace blink {

ElementSMILAnimations::ElementSMILAnimations() = default;

void ElementSMILAnimations::AddAnimation(const QualifiedName& attribute,
                                         SVGAnimationElement* animation) {
  auto& sandwich = sandwiches_.insert(attribute, nullptr).stored_value->value;
  if (!sandwich)
    sandwich = MakeGarbageCollected<SMILAnimationSandwich>();

  sandwich->Add(animation);
}

void ElementSMILAnimations::RemoveAnimation(const QualifiedName& attribute,
                                            SVGAnimationElement* animation) {
  auto it = sandwiches_.find(attribute);
  CHECK(it != sandwiches_.end());

  SMILAnimationSandwich* sandwich = it->value;
  const bool should_clear = sandwich->Remove(animation);

  if (sandwich->IsEmpty()) {
    sandwiches_.erase(it);
  }

  // Clearing the animation value can re-entrantly mutate `sandwiches_`, so
  // clear only after the sandwich has been removed.
  if (should_clear) {
    animation->CreateAnimationUpdate()->Apply(*animation->targetElement());
  }
}

bool ElementSMILAnimations::UpdateSandwichesAndComputeUpdate(
    SMILTime elapsed,
    UpdateQueue& update_queue) {
  bool have_updates = false;
  HeapVector<Member<SMILAnimationSandwich>> sandwiches(sandwiches_.Values());
  for (SMILAnimationSandwich* sandwich : sandwiches) {
    if (!sandwich->UpdateActive(elapsed)) {
      continue;
    }
    update_queue.push_back(sandwich->ComputeAnimationUpdate());
    have_updates = true;
  }
  return have_updates;
}

void ElementSMILAnimations::Trace(Visitor* visitor) const {
  visitor->Trace(sandwiches_);
}

}  // namespace blink
