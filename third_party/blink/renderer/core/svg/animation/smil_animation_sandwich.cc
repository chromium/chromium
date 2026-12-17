/*
 * Copyright (C) 2008 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/svg/animation/smil_animation_sandwich.h"

#include <algorithm>

#include "base/compiler_specific.h"
#include "third_party/blink/renderer/core/svg/animation/smil_animation_update.h"
#include "third_party/blink/renderer/core/svg/animation/smil_animation_value.h"
#include "third_party/blink/renderer/core/svg/svg_animation_element.h"

namespace blink {

namespace {

struct PriorityCompare {
  PriorityCompare(SMILTime elapsed) : elapsed_(elapsed) {}
  bool operator()(const Member<SVGSMILElement>& a,
                  const Member<SVGSMILElement>& b) {
    return b->IsHigherPriorityThan(a.Get(), elapsed_);
  }
  SMILTime elapsed_;
};

}  // namespace

SMILAnimationSandwich::SMILAnimationSandwich() = default;

void SMILAnimationSandwich::Add(SVGAnimationElement* animation) {
  DCHECK(!sandwich_.Contains(animation));
  sandwich_.push_back(animation);
}

bool SMILAnimationSandwich::Remove(SVGAnimationElement* animation) {
  auto position = std::ranges::find(sandwich_, animation);
  CHECK(sandwich_.end() != position);
  sandwich_.erase(position);
  // Clear the animated value when there are active animation elements but the
  // sandwich is empty.
  if (!active_.empty() && sandwich_.empty()) {
    active_.Shrink(0);
    return true;
  }
  return false;
}

bool SMILAnimationSandwich::UpdateActive(SMILTime presentation_time) {
  if (!std::ranges::is_sorted(sandwich_, PriorityCompare(presentation_time))) {
    std::ranges::sort(sandwich_, PriorityCompare(presentation_time));
  }

  const bool was_active = !active_.empty();
  active_.Shrink(0);
  active_.reserve(sandwich_.size());
  // Build the contributing/active sandwich.
  for (auto& animation : sandwich_) {
    if (!animation->IsContributing(presentation_time))
      continue;
    animation->UpdateProgressState(presentation_time);
    active_.push_back(animation);
  }
  // If the sandwich was previously active but no longer is, any animated value
  // needs to be cleared.
  return !active_.empty() || was_active;
}

bool SMILAnimationSandwich::ApplyAnimationValues() {
  // For now we need an element to setup and apply an animation. Any animation
  // element in the sandwich will do.
  SVGAnimationElement* animation = sandwich_.front();
  SmilAnimationUpdate* update = animation->CreateAnimationUpdate();

  if (active_.empty()) {
    update->Apply(*animation->targetElement());
    return false;
  }

  // Animations have to be applied lowest to highest prio.
  //
  // Only calculate the relevant animations. If we actually set the
  // animation value, we don't need to calculate what is beneath it
  // in the sandwich.
  wtf_size_t sandwich_start = active_.size();
  while (sandwich_start != 0) {
    if (active_[--sandwich_start]->OverwritesUnderlyingAnimationValue()) {
      break;
    }
  }

  // Only reset the animated type to the base value once for
  // the lowest priority animation that animates and
  // contributes to a particular element/attribute pair.
  SMILAnimationValue animation_value = animation->CreateAnimationValue();

  for (; sandwich_start < active_.size(); ++sandwich_start) {
    active_[sandwich_start]->ApplyAnimation(animation_value);
  }

  update->SetAnimationValue(animation_value);
  update->Apply(*animation->targetElement());
  return true;
}

void SMILAnimationSandwich::Trace(Visitor* visitor) const {
  visitor->Trace(sandwich_);
  visitor->Trace(active_);
}

}  // namespace blink
