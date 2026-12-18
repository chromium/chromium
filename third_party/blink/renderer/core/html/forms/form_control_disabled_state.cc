// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/form_control_disabled_state.h"

#include "base/check.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/forms/html_field_set_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/forms/html_range_group_element.h"
#include "third_party/blink/renderer/core/html/forms/listed_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element_base.h"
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
  } else if (auto* const menu_item =
                 DynamicTo<HTMLMenuItemElementBase>(element)) {
    menu_item->AncestorDisabledStateWasChanged();
  }
}

}  // namespace

HTMLRangeGroupElement* FormControlDisabledState::NearestRangeGroupForInput(
    HTMLInputElement& input) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  if (input.FormControlType() != mojom::blink::FormControlType::kInputRange) {
    return nullptr;
  }
  return Traversal<HTMLRangeGroupElement>::FirstAncestor(input);
}

void FormControlDisabledState::InputRangeGroupMembershipChanged(
    HTMLInputElement& input,
    HTMLRangeGroupElement* old_group) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  auto* const new_group = NearestRangeGroupForInput(input);
  if (old_group) {
    old_group->ParticipantDisabledStateChanged(
        DisabledChangedReason::kDisablednessDependencyChanged);
  }
  if (new_group && new_group != old_group) {
    new_group->ParticipantDisabledStateChanged(
        DisabledChangedReason::kDisablednessDependencyChanged);
  }
}

void FormControlDisabledState::NotifyRangeGroupOfInputDisabledStateChange(
    HTMLInputElement& input,
    DisabledChangedReason reason) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  if (auto* const group = NearestRangeGroupForInput(input)) {
    group->ParticipantDisabledStateChanged(reason);
  }
}

void FormControlDisabledState::InvalidateRangeGroupAndDescendants(
    HTMLRangeGroupElement& group) {
  {
    EventDispatchForbiddenScope event_forbidden;
    for (HTMLElement& element : Traversal<HTMLElement>::DescendantsOf(group)) {
      NotifyControlDisabledStateChanged(element);
    }
  }
  // Recompute only after descendant inherited-state caches are invalidated.
  group.ParticipantDisabledStateChanged(
      DisabledChangedReason::kDisablednessDependencyChanged);
}

Element*
FormControlDisabledState::InvalidateFieldsetDescendantsAndFindFocusedOne(
    HTMLFieldSetElement& fieldset,
    Element& base,
    DisabledChangedReason reason) {
  Element* focused_element = fieldset.AdjustedFocusedElementInTreeScope();
  bool should_blur = false;
  {
    EventDispatchForbiddenScope event_forbidden;
    for (HTMLElement& element : Traversal<HTMLElement>::DescendantsOf(base)) {
      if (auto* control = DynamicTo<HTMLFormControlElement>(element)) {
        control->AncestorDisabledStateWasChanged(reason);
      } else if (element.IsFormAssociatedCustomElement()) {
        element.EnsureElementInternals().AncestorDisabledStateWasChanged(
            reason);
      } else if (auto* menu_item =
                     DynamicTo<HTMLMenuItemElementBase>(element)) {
        menu_item->AncestorDisabledStateWasChanged();
      } else {
        continue;
      }
      if (focused_element == &element && element.IsDisabledFormControl()) {
        should_blur = true;
      }
    }
  }
  return should_blur ? focused_element : nullptr;
}

void FormControlDisabledState::ReconcileStatePreservingMove(
    Element& moved_subtree,
    ContainerNode& old_parent) {
  CHECK(RuntimeEnabledFeatures::RangeGroupEnabled());
  const bool atomic_move_in_progress =
      moved_subtree.GetDocument().StatePreservingAtomicMoveInProgress();
  CHECK(atomic_move_in_progress);
  auto* const old_group =
      Traversal<HTMLRangeGroupElement>::FirstAncestorOrSelf(old_parent);
  auto* const new_group =
      Traversal<HTMLRangeGroupElement>::FirstAncestor(moved_subtree);
  const bool has_disabled_fieldsets =
      moved_subtree.GetDocument().HasAtLeastOneDisabledFieldset();
  if (!old_group && !new_group && !has_disabled_fieldsets) {
    // Internal participant ownership is unchanged, with no enclosing group or
    // disabled fieldset to affect inherited state.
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
      InvalidateRangeGroupAndDescendants(*old_group);
    }
    if (new_group && new_group == moved_subtree.parentNode() &&
        moved_subtree.parentNode() != &old_parent &&
        new_group->FastHasAttribute(html_names::kDisabledAttr)) {
      InvalidateRangeGroupAndDescendants(*new_group);
    }
  }
}

}  // namespace blink
