// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_range_group_element.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/html/forms/form_control_disabled_state.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/forms/listed_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

namespace {

template <typename Callback>
void VisitParticipantRangeInputs(const HTMLRangeGroupElement& group,
                                 Callback callback) {
  for (Node* node = NodeTraversal::FirstWithin(group); node;) {
    if (IsA<HTMLRangeGroupElement>(*node)) {
      node = NodeTraversal::NextSkippingChildren(*node, &group);
      continue;
    }
    if (auto* const input = DynamicTo<HTMLInputElement>(node);
        input && input->FormControlType() ==
                     mojom::blink::FormControlType::kInputRange) {
      if (!callback(*input)) {
        return;
      }
    }
    node = NodeTraversal::Next(*node, &group);
  }
}

}  // namespace

HTMLRangeGroupElement::HTMLRangeGroupElement(Document& document)
    : HTMLFormControlElement(html_names::kRangegroupTag, document) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
}

HTMLLegendElement* HTMLRangeGroupElement::Legend() const {
  return Traversal<HTMLLegendElement>::FirstChild(*this);
}

mojom::blink::FormControlType HTMLRangeGroupElement::FormControlType() const {
  return mojom::blink::FormControlType::kRangeGroup;
}

const AtomicString& HTMLRangeGroupElement::FormControlTypeAsString() const {
  return html_names::kRangegroupTag.LocalName();
}

FocusableState HTMLRangeGroupElement::SupportsFocus(
    UpdateBehavior update_behavior) const {
  if (IsDisabledFormControl()) {
    return FocusableState::kNotFocusable;
  }
  return HTMLElement::SupportsFocus(update_behavior);
}

bool HTMLRangeGroupElement::IsDisabledFormControl() const {
  if (HTMLFormControlElement::IsDisabledFormControl()) {
    return true;
  }
  if (!participant_disabled_state_cache_valid_) {
    bool has_participants = false;
    bool all_participants_disabled = true;
    VisitParticipantRangeInputs(*this, [&](HTMLInputElement& input) {
      has_participants = true;
      all_participants_disabled &=
          input.HTMLFormControlElement::IsDisabledFormControl();
      return all_participants_disabled;
    });
    all_participants_disabled_ = has_participants && all_participants_disabled;
    participant_disabled_state_cache_valid_ = true;
  }
  return all_participants_disabled_;
}

void HTMLRangeGroupElement::DisabledAttributeChanged(
    DisabledChangedReason reason) {
  HTMLFormControlElement::DisabledAttributeChanged(reason);
  FormControlDisabledState::InvalidateRangeGroupAndDescendants(*this);
}

void HTMLRangeGroupElement::AncestorDisabledStateWasChanged(
    DisabledChangedReason reason) {
  ancestor_disabled_state_ = AncestorDisabledState::kUnknown;
  participant_disabled_state_cache_valid_ = false;
  // The disabled ancestor updates descendants itself. Do not traverse twice.
  HTMLFormControlElement::DisabledAttributeChanged(reason);
}

void HTMLRangeGroupElement::ChildrenChanged(const ChildrenChange& change) {
  HTMLFormControlElement::ChildrenChanged(change);
  if (change.affects_elements == ChildrenChangeAffectsElements::kNo ||
      (change.sibling_changed &&
       !IsA<HTMLLegendElement>(change.sibling_changed))) {
    return;
  }
  if (!FastHasAttribute(html_names::kDisabledAttr) ||
      change.IsStatePreservingAtomicMove()) {
    return;
  }
  // Inserting, removing, or moving a direct legend can change which inputs
  // are exempt, even if the changed legend has no range inputs itself.
  FormControlDisabledState::InvalidateRangeGroupAndDescendants(*this);
}

void HTMLRangeGroupElement::ParticipantDisabledStateChanged(
    DisabledChangedReason reason) {
  participant_disabled_state_cache_valid_ = false;
  HTMLFormControlElement::DisabledAttributeChanged(reason);
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    cache->MarkElementDirty(this);
  }
}

}  // namespace blink
