// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/style/style_trigger_attachment.h"

#include <algorithm>

#include "base/memory/values_equivalent.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_animation_trigger_behavior.h"
#include "third_party/blink/renderer/core/animation/animation_trigger.h"
#include "third_party/blink/renderer/core/animation/css/css_animation.h"

namespace blink {

bool operator==(const StyleTriggerAttachment& lhs,
                const StyleTriggerAttachment& rhs) {
  return base::ValuesEquivalent(lhs.trigger_name_, rhs.trigger_name_) &&
         lhs.enter_behavior_ == rhs.enter_behavior_ &&
         lhs.exit_behavior_ == rhs.exit_behavior_;
}

bool TriggerAttachmentsEqual(const StyleTriggerAttachmentVector* lhs,
                             const StyleTriggerAttachmentVector* rhs) {
  return base::ValuesEquivalent(
      lhs, rhs,
      [](const StyleTriggerAttachmentVector& lhs_vec,
         const StyleTriggerAttachmentVector& rhs_vec) {
        return std::ranges::equal(
            lhs_vec, rhs_vec, [](const auto& lhs_item, const auto& rhs_item) {
              return base::ValuesEquivalent(lhs_item, rhs_item);
            });
      });
}

void StyleTriggerAttachment::Attach(AnimationTrigger& trigger,
                                    const TriggerScopedName& scope,
                                    CSSAnimation& animation) const {
  DCHECK(animation.OwningElement());
  std::optional<V8AnimationTriggerBehavior> enter_behavior(enter_behavior_);

  std::optional<V8AnimationTriggerBehavior> exit_behavior(
      exit_behavior_ ? exit_behavior_.value()
                     : V8AnimationTriggerBehavior::Enum::kNone);

  // This method attaches animations to triggers based on CSS declarations which
  // should only parse valid behaviors.
  DCHECK(enter_behavior && exit_behavior);

  trigger.addAnimation(&animation, *enter_behavior, *exit_behavior,
                       ASSERT_NO_EXCEPTION);
  animation.SetNamedTriggerAttachment(&scope, &trigger);
}

}  // namespace blink
