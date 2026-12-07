/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2010 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "third_party/blink/renderer/core/html/forms/html_field_set_element.h"

#include "base/auto_reset.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/node_lists_node_data.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/forms/layout_fieldset.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/std_lib_extras.h"

namespace blink {

using mojom::blink::FormControlType;

namespace {

bool WillReattachChildLayoutObject(const Element& parent) {
  for (const Node* child = LayoutTreeBuilderTraversal::FirstChild(parent);
       child; child = LayoutTreeBuilderTraversal::NextSibling(*child)) {
    if (child->NeedsReattachLayoutTree()) {
      return true;
    }
    const auto* element = DynamicTo<Element>(child);
    if (!element || !element->ChildNeedsReattachLayoutTree()) {
      continue;
    }
    if (const ComputedStyle* style = element->GetComputedStyle()) {
      if (style->Display() == EDisplay::kContents &&
          WillReattachChildLayoutObject(*element)) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

void HTMLFieldSetElement::ParseAttribute(
    const AttributeModificationParams& params) {
  const QualifiedName& name = params.name;
  const AtomicString& old_value = params.old_value;
  const AtomicString& new_value = params.new_value;

  if (name == html_names::kCheckableAttr) {
    // Uncheck all child menu items, if any exist, when `checkable` content
    // attribute is removed.
    if (new_value.IsNull()) {
      UpdateMenuItemCheckableExclusivity(/*checked_menu_item=*/nullptr);
    } else if (EqualIgnoringAsciiCase(new_value, keywords::kSingle) &&
               !old_value.IsNull()) {
      HTMLMenuItemElement* first_checked_menu_item = nullptr;
      for (HTMLMenuItemElement& menu_item :
           Traversal<HTMLMenuItemElement>::DescendantsOf(*this)) {
        if (menu_item.checked()) {
          first_checked_menu_item = &menu_item;
          break;
        }
      }
      UpdateMenuItemCheckableExclusivity(first_checked_menu_item);
    }
  } else {
    HTMLFormControlElement::ParseAttribute(params);
  }
}

HTMLFieldSetElement::HTMLFieldSetElement(Document& document)
    : HTMLFormControlElement(html_names::kFieldsetTag, document) {
  // This class has DidRecalcStyle().
  SetHasCustomStyleCallbacks();
}

bool HTMLFieldSetElement::MatchesValidityPseudoClasses() const {
  return true;
}

bool HTMLFieldSetElement::IsValidElement() {
  for (Element* element : *elements()) {
    if (auto* html_form_element = DynamicTo<HTMLFormControlElement>(element)) {
      if (!html_form_element->IsNotCandidateOrValid())
        return false;
    } else if (auto* html_element = DynamicTo<HTMLElement>(element)) {
      if (html_element->IsFormAssociatedCustomElement() &&
          !element->EnsureElementInternals().IsNotCandidateOrValid())
        return false;
    }
  }
  return true;
}

bool HTMLFieldSetElement::IsSubmittableElement() {
  return false;
}

// Returns a disabled focused element if it's in descendants of |base|.
Element*
HTMLFieldSetElement::InvalidateDescendantDisabledStateAndFindFocusedOne(
    Element& base,
    DisabledChangedReason reason) {
  Element* focused_element = AdjustedFocusedElementInTreeScope();
  bool should_blur = false;
  {
    EventDispatchForbiddenScope event_forbidden;
    for (HTMLElement& element : Traversal<HTMLElement>::DescendantsOf(base)) {
      if (auto* control = DynamicTo<HTMLFormControlElement>(element)) {
        control->AncestorDisabledStateWasChanged(reason);
      } else if (element.IsFormAssociatedCustomElement()) {
        element.EnsureElementInternals().AncestorDisabledStateWasChanged(
            reason);
      } else {
        continue;
      }
      if (focused_element == &element && element.IsDisabledFormControl())
        should_blur = true;
    }
  }
  return should_blur ? focused_element : nullptr;
}

void HTMLFieldSetElement::DisabledAttributeChanged(
    DisabledChangedReason reason) {
  bool was_disabled = IsSelfDisabledIgnoringAncestors();
  // This element must be updated before the style of nodes in its subtree gets
  // recalculated.
  HTMLFormControlElement::DisabledAttributeChanged(reason);
  if (was_disabled != IsSelfDisabledIgnoringAncestors()) {
    Document& document = GetDocument();
    if (was_disabled) {
      document.DecrementDisabledFieldsetCount();
    } else {
      document.IncrementDisabledFieldsetCount();
    }
  }
  if (Element* focused_element =
          InvalidateDescendantDisabledStateAndFindFocusedOne(*this, reason)) {
    if (!RuntimeEnabledFeatures::
            AvoidSynchronousBlurOnFieldsetChangeEnabled()) {
      focused_element->blur();
    }
  }
}

void HTMLFieldSetElement::AncestorDisabledStateWasChanged(
    DisabledChangedReason reason) {
  ancestor_disabled_state_ = AncestorDisabledState::kUnknown;
  // Do not re-enter HTMLFieldSetElement::DisabledAttributeChanged(), so that
  // we only invalidate this element's own disabled state and do not traverse
  // the descendants.
  HTMLFormControlElement::DisabledAttributeChanged(reason);
}

Node::InsertionNotificationRequest HTMLFieldSetElement::InsertedInto(
    ContainerNode& insertion_point) {
  if (insertion_point.isConnected()) {
    GetDocument().IncrementConnectedFieldsetCount();
  }
  return HTMLFormControlElement::InsertedInto(insertion_point);
}

void HTMLFieldSetElement::RemovedFrom(ContainerNode& insertion_point) {
  if (insertion_point.isConnected()) {
    GetDocument().DecrementConnectedFieldsetCount();
  }
  HTMLFormControlElement::RemovedFrom(insertion_point);
}

void HTMLFieldSetElement::DidMoveToNewDocument(Document& old_document) {
  HTMLFormControlElement::DidMoveToNewDocument(old_document);
  if (IsSelfDisabledIgnoringAncestors()) {
    old_document.DecrementDisabledFieldsetCount();
    GetDocument().IncrementDisabledFieldsetCount();
  }
}

void HTMLFieldSetElement::ChildrenChanged(const ChildrenChange& change) {
  HTMLFormControlElement::ChildrenChanged(change);
  Element* focused_element = nullptr;
  {
    EventDispatchForbiddenScope event_forbidden;
    for (HTMLLegendElement& legend :
         Traversal<HTMLLegendElement>::ChildrenOf(*this)) {
      if (Element* element = InvalidateDescendantDisabledStateAndFindFocusedOne(
              legend, DisabledChangedReason::kFieldsetChildrenChanged)) {
        focused_element = element;
      }
    }
  }
  if (!RuntimeEnabledFeatures::AvoidSynchronousBlurOnFieldsetChangeEnabled() &&
      !GetDocument().StatePreservingAtomicMoveInProgress() && focused_element) {
    focused_element->blur();
  }
}

FocusableState HTMLFieldSetElement::SupportsFocus(
    UpdateBehavior update_behavior) const {
  if (IsDisabledFormControl()) {
    return FocusableState::kNotFocusable;
  }
  return HTMLElement::SupportsFocus(update_behavior);
}

FormControlType HTMLFieldSetElement::FormControlType() const {
  return FormControlType::kFieldset;
}

const AtomicString& HTMLFieldSetElement::FormControlTypeAsString() const {
  DEFINE_STATIC_LOCAL(const AtomicString, fieldset, ("fieldset"));
  return fieldset;
}

LayoutObject* HTMLFieldSetElement::CreateLayoutObject(const ComputedStyle&) {
  return MakeGarbageCollected<LayoutFieldset>(this);
}

void HTMLFieldSetElement::DidRecalcStyle(const StyleRecalcChange change) {
  if (ChildNeedsReattachLayoutTree() && WillReattachChildLayoutObject(*this))
    SetNeedsReattachLayoutTree();
}

HTMLLegendElement* HTMLFieldSetElement::Legend() const {
  return Traversal<HTMLLegendElement>::FirstChild(*this);
}

HTMLCollection* HTMLFieldSetElement::elements() {
  return EnsureCachedCollection<HTMLCollection>(kFormControls);
}

bool HTMLFieldSetElement::IsDisabledFormControl() const {
  // The fieldset element itself should never be considered disabled, it is
  // only supposed to affect its descendants:
  // https://html.spec.whatwg.org/multipage/form-control-infrastructure.html#concept-fe-disabled
  return false;
}

HTMLFieldSetElement::Checkable HTMLFieldSetElement::CheckableState() const {
  const AtomicString& attr = FastGetAttribute(html_names::kCheckableAttr);
  if (attr.IsNull()) {
    // missing value default
    return Checkable::None;
  }
  if (EqualIgnoringAsciiCase(attr, keywords::kSingle)) {
    // "single"
    return Checkable::Single;
  }
  // "multiple"; invalid value default; empty value default
  return Checkable::Multiple;
}

void HTMLFieldSetElement::UpdateMenuItemCheckableExclusivity(
    HTMLMenuItemElement* checked_menu_item) {
  // If `checked_menu_item` is null, then uncheck *all* child menuitems.
  DCHECK(!checked_menu_item || checked_menu_item->checked());
  DCHECK_NE(CheckableState(), Checkable::Multiple);

  for (HTMLMenuItemElement& menu_item :
       Traversal<HTMLMenuItemElement>::DescendantsOf(*this)) {
    if (&menu_item != checked_menu_item) {
      menu_item.setChecked(false,
                           HTMLMenuItemElement::CheckedBehavior::kNoEvents);
    }
  }
}

// <fieldset> should never be considered disabled, but should still match the
// :enabled or :disabled pseudo-classes according to whether the attribute is
// set or not. See here for context:
// https://github.com/whatwg/html/issues/5886#issuecomment-1582410112
bool HTMLFieldSetElement::MatchesEnabledPseudoClass() const {
  return !IsActuallyDisabled();
}
bool HTMLFieldSetElement::MatchesDisabledPseudoClass() const {
  return IsActuallyDisabled();
}

}  // namespace blink
