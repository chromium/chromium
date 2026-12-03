// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_range_group_element.h"

#include "base/check.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/forms/listed_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

namespace {

void NotifyControlDisabledStateChanged(HTMLElement& element) {
  if (auto* const control = DynamicTo<HTMLFormControlElement>(element)) {
    control->AncestorDisabledStateWasChanged(
        DisabledChangedReason::kDisablednessDependencyChanged);
  } else if (element.IsFormAssociatedCustomElement()) {
    element.EnsureElementInternals().AncestorDisabledStateWasChanged(
        DisabledChangedReason::kDisablednessDependencyChanged);
  }
}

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

// static
HTMLRangeGroupElement* HTMLRangeGroupElement::NearestAncestorForRangeInput(
    HTMLInputElement& input) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  if (input.FormControlType() != mojom::blink::FormControlType::kInputRange) {
    return nullptr;
  }
  return Traversal<HTMLRangeGroupElement>::FirstAncestor(input);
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
  NotifyDescendantsDisabledStateChanged();
}

void HTMLRangeGroupElement::NotifyDescendantsDisabledStateChanged() {
  {
    EventDispatchForbiddenScope event_forbidden;
    for (HTMLElement& element : Traversal<HTMLElement>::DescendantsOf(*this)) {
      NotifyControlDisabledStateChanged(element);
    }
  }
  // Recompute only after descendant inherited-state caches are invalidated.
  ParticipantDisabledStateChanged(
      DisabledChangedReason::kDisablednessDependencyChanged);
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
      GetDocument().StatePreservingAtomicMoveInProgress()) {
    return;
  }
  // Inserting, removing, or moving a direct legend can change which inputs
  // are exempt, even if the changed legend has no range inputs itself.
  NotifyDescendantsDisabledStateChanged();
}

void HTMLRangeGroupElement::ParticipantDisabledStateChanged(
    DisabledChangedReason reason) {
  participant_disabled_state_cache_valid_ = false;
  HTMLFormControlElement::DisabledAttributeChanged(reason);
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    cache->MarkElementDirty(this);
  }
}

void HTMLRangeGroupElement::ReconcileDisabledStateAfterMove(
    Element& moved_subtree,
    ContainerNode& old_parent) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  CHECK(moved_subtree.GetDocument().StatePreservingAtomicMoveInProgress());
  auto* const old_group =
      Traversal<HTMLRangeGroupElement>::FirstAncestorOrSelf(old_parent);
  auto* const new_group =
      Traversal<HTMLRangeGroupElement>::FirstAncestor(moved_subtree);
  // Internal ownership is unchanged and no ancestor can affect disabledness.
  if (!old_group && !new_group &&
      !moved_subtree.GetDocument().HasAtLeastOneDisabledFieldset()) {
    return;
  }
  if (new_group != old_group) {
    if (old_group) {
      old_group->ParticipantDisabledStateChanged(
          DisabledChangedReason::kDisablednessDependencyChanged);
    }
    if (new_group) {
      new_group->ParticipantDisabledStateChanged(
          DisabledChangedReason::kDisablednessDependencyChanged);
    }
  }
  for (Node& node : NodeTraversal::InclusiveDescendantsOf(moved_subtree)) {
    if (auto* const element = DynamicTo<HTMLElement>(node)) {
      NotifyControlDisabledStateChanged(*element);
    }
  }
  // Moving a direct legend can also affect controls left in either group.
  if (IsA<HTMLLegendElement>(moved_subtree)) {
    if (old_group && old_group == &old_parent &&
        old_group->FastHasAttribute(html_names::kDisabledAttr)) {
      old_group->NotifyDescendantsDisabledStateChanged();
    }
    if (new_group && new_group == moved_subtree.parentNode() &&
        moved_subtree.parentNode() != &old_parent &&
        new_group->FastHasAttribute(html_names::kDisabledAttr)) {
      new_group->NotifyDescendantsDisabledStateChanged();
    }
  }
}

}  // namespace blink
