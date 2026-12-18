/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/dom/pseudo_element.h"

#include <utility>

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/post_style_update_scope.h"
#include "third_party/blink/renderer/core/css/resolver/style_adjuster.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_containment_scope.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/first_letter_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/interest_button_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_button_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element_base.h"
#include "third_party/blink/renderer/core/html/html_quote_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/layout/generated_children.h"
#include "third_party/blink/renderer/core/layout/layout_counter.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_quote.h"
#include "third_party/blink/renderer/core/layout/list/list_marker.h"
#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/skeleton/skeleton_pseudo_element.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/content_data.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_pseudo_element_base.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

using mojom::blink::FormControlType;

namespace {

// ::scroll-marker-group is represented internally as
// kPseudoIdScrollMarkerGroupBefore or kPseudoIdScrollMarkerGroupAfter,
// depending on scroll-marker property of originating element.
// But the have to resolve to kPseudoIdScrollMarkerGroup to
// correctly match CSS rules to the ::scroll-marker-group element.
PseudoId ResolvePseudoIdAlias(PseudoId pseudo_id) {
  switch (pseudo_id) {
    case kPseudoIdScrollMarkerGroupBefore:
    case kPseudoIdScrollMarkerGroupAfter:
      return kPseudoIdScrollMarkerGroup;
    default:
      return pseudo_id;
  }
}

}  // namespace

PseudoElement* PseudoElement::Create(Element* parent,
                                     PseudoId pseudo_id,
                                     const AtomicString& pseudo_argument) {
  if (pseudo_id == kPseudoIdCheckMark) {
    if (!IsA<HTMLOptionElement>(parent) &&
        !IsA<HTMLMenuItemCheckableElementBase>(parent) &&
        !IsA<HTMLInputElement>(parent)) {
      // The `::checkmark` pseudo-element should only be created for option,
      // menuitemcheckbox, menuitemradio, and input (checkbox and radio)
      // elements.
      return nullptr;
    }
  }

  if (pseudo_id == kPseudoIdPickerIcon) {
    if (!IsA<HTMLSelectElement>(parent)) {
      // The `::picker-icon` pseudo-element should only be created for select
      // elements.
      return nullptr;
    }
  }

  if (pseudo_id == kPseudoIdExpandIcon) {
    // The ::expand-icon pseudo-element should only be created for menuitem
    // elements which are inside a menulist and are set up to invoke a submenu.
    auto* menuitem = DynamicTo<HTMLMenuItemElement>(parent);
    if (!menuitem || !menuitem->ShouldHaveExpandIcon()) {
      return nullptr;
    }
  }

  if (pseudo_id == kPseudoIdInterestButton) {
    CHECK(RuntimeEnabledFeatures::HTMLInterestForInterestButtonPseudoEnabled(
        parent->GetDocument().GetExecutionContext()));
    if (!parent->InterestForElement(Element::InterestForType::kExplicitOnly)) {
      // The `::interest-button` pseudo-element should only be created for
      // elements with the `interestfor` attribute.
      return nullptr;
    }
    return MakeGarbageCollected<InterestButtonPseudoElement>(parent, pseudo_id);
  }

  if (pseudo_id == kPseudoIdFirstLetter) {
    return MakeGarbageCollected<FirstLetterPseudoElement>(parent);
  } else if (IsTransitionPseudoElement(pseudo_id)) {
    auto* transition = ViewTransitionUtils::GetTransition(*parent);
    DCHECK(transition);
    return transition->CreatePseudoElement(parent, pseudo_id, pseudo_argument);
  } else if (ResolvePseudoIdAlias(pseudo_id) == kPseudoIdScrollMarkerGroup) {
    return MakeGarbageCollected<ScrollMarkerGroupPseudoElement>(parent,
                                                                pseudo_id);
  } else if (pseudo_id == kPseudoIdScrollMarker) {
    return MakeGarbageCollected<ScrollMarkerPseudoElement>(parent);
  } else if (pseudo_id == kPseudoIdScrollButtonBlockStart ||
             pseudo_id == kPseudoIdScrollButtonInlineStart ||
             pseudo_id == kPseudoIdScrollButtonInlineEnd ||
             pseudo_id == kPseudoIdScrollButtonBlockEnd) {
    return MakeGarbageCollected<ScrollButtonPseudoElement>(parent, pseudo_id);
  } else if (pseudo_id == kPseudoIdSkeleton) {
    return MakeGarbageCollected<SkeletonPseudoElement>(parent);
  }
  DCHECK(pseudo_id == kPseudoIdAfter || pseudo_id == kPseudoIdBefore ||
         pseudo_id == kPseudoIdCheckMark || pseudo_id == kPseudoIdPickerIcon ||
         pseudo_id == kPseudoIdExpandIcon ||
         pseudo_id == kPseudoIdInterestButton ||
         pseudo_id == kPseudoIdBackdrop || pseudo_id == kPseudoIdMarker ||
         pseudo_id == kPseudoIdColumn ||
         pseudo_id == kPseudoIdOverscrollAreaParent);
  return MakeGarbageCollected<PseudoElement>(parent, pseudo_id,
                                             pseudo_argument);
}

const QualifiedName& PseudoElementTagName(PseudoId pseudo_id) {
  switch (pseudo_id) {
    case kPseudoIdSelection: {
      static const base::NoDestructor<QualifiedName> selection(
          AtomicString::FromLiteral<"::selection">());
      return *selection;
    }
    case kPseudoIdTargetText: {
      static const base::NoDestructor<QualifiedName> target_text(
          AtomicString::FromLiteral<"::target-text">());
      return *target_text;
    }
    case kPseudoIdSpellingError: {
      static const base::NoDestructor<QualifiedName> spelling_error(
          AtomicString::FromLiteral<"::spelling-error">());
      return *spelling_error;
    }
    case kPseudoIdGrammarError: {
      static const base::NoDestructor<QualifiedName> grammar_error(
          AtomicString::FromLiteral<"::grammar-error">());
      return *grammar_error;
    }
    case kPseudoIdSearchText: {
      static const base::NoDestructor<QualifiedName> search_text(
          AtomicString::FromLiteral<"::search-text">());
      return *search_text;
    }
    case kPseudoIdHighlight: {
      static const base::NoDestructor<QualifiedName> highlight(
          AtomicString::FromLiteral<"::highlight">());
      return *highlight;
    }
    case kPseudoIdAfter: {
      static const base::NoDestructor<QualifiedName> after(
          AtomicString::FromLiteral<"::after">());
      return *after;
    }
    case kPseudoIdBefore: {
      static const base::NoDestructor<QualifiedName> before(
          AtomicString::FromLiteral<"::before">());
      return *before;
    }
    case kPseudoIdCheckMark: {
      static const base::NoDestructor<QualifiedName> check(
          AtomicString::FromLiteral<"::checkmark">());
      return *check;
    }
    case kPseudoIdPickerIcon: {
      static const base::NoDestructor<QualifiedName> picker_icon(
          AtomicString::FromLiteral<"::picker-icon">());
      return *picker_icon;
    }
    case kPseudoIdExpandIcon: {
      static const base::NoDestructor<QualifiedName> expand_icon(
          AtomicString::FromLiteral<"::expand-icon">());
      return *expand_icon;
    }
    case kPseudoIdInterestButton: {
      static const base::NoDestructor<QualifiedName> interest_button(
          AtomicString::FromLiteral<"::interest-button">());
      return *interest_button;
    }
    case kPseudoIdBackdrop: {
      static const base::NoDestructor<QualifiedName> backdrop(
          AtomicString::FromLiteral<"::backdrop">());
      return *backdrop;
    }
    case kPseudoIdColumn: {
      static const base::NoDestructor<QualifiedName> first_letter(
          AtomicString::FromLiteral<"::column">());
      return *first_letter;
    }
    case kPseudoIdFirstLetter: {
      static const base::NoDestructor<QualifiedName> first_letter(
          AtomicString::FromLiteral<"::first-letter">());
      return *first_letter;
    }
    case kPseudoIdMarker: {
      static const base::NoDestructor<QualifiedName> marker(
          AtomicString::FromLiteral<"::marker">());
      return *marker;
    }
    case kPseudoIdOverscrollAreaParent: {
      static const base::NoDestructor<QualifiedName> overscroll_area_parent(
          AtomicString::FromLiteral<"::internal-overscroll-area-parent">());
      return *overscroll_area_parent;
    }
    case kPseudoIdScrollMarkerGroup: {
      static const base::NoDestructor<QualifiedName> scroll_marker_group(
          AtomicString::FromLiteral<"::scroll-marker-group">());
      return *scroll_marker_group;
    }
    case kPseudoIdScrollButton: {
      static const base::NoDestructor<QualifiedName> scroll_button(
          AtomicString::FromLiteral<"::scroll-button">());
      return *scroll_button;
    }
    case kPseudoIdScrollButtonBlockStart: {
      static const base::NoDestructor<QualifiedName> scroll_button_block_start(
          AtomicString::FromLiteral<"::scroll-button(block-start)">());
      return *scroll_button_block_start;
    }
    case kPseudoIdScrollButtonInlineStart: {
      static const base::NoDestructor<QualifiedName> scroll_button_inline_start(
          AtomicString::FromLiteral<"::scroll-button(inline-start)">());
      return *scroll_button_inline_start;
    }
    case kPseudoIdScrollButtonInlineEnd: {
      static const base::NoDestructor<QualifiedName> scroll_button_inline_end(
          AtomicString::FromLiteral<"::scroll-button(inline-end)">());
      return *scroll_button_inline_end;
    }
    case kPseudoIdScrollButtonBlockEnd: {
      static const base::NoDestructor<QualifiedName> scroll_button_block_end(
          AtomicString::FromLiteral<"::scroll-button(block-end)">());
      return *scroll_button_block_end;
    }
    case kPseudoIdScrollMarker: {
      static const base::NoDestructor<QualifiedName> scroll_marker(
          AtomicString::FromLiteral<"::scroll-marker">());
      return *scroll_marker;
    }
    case kPseudoIdViewTransition: {
      static const base::NoDestructor<QualifiedName> transition(
          AtomicString::FromLiteral<"::view-transition">());
      return *transition;
    }
    case kPseudoIdViewTransitionGroup: {
      // TODO(khushalsagar) : Update these tag names to include the additional
      // ID.
      static const base::NoDestructor<QualifiedName> transition_container(
          AtomicString::FromLiteral<"::view-transition-group">());
      return *transition_container;
    }
    case kPseudoIdViewTransitionGroupChildren: {
      static const base::NoDestructor<QualifiedName> transition_nested_groups(
          AtomicString::FromLiteral<"::view-transition-group-children">());
      return *transition_nested_groups;
    }
    case kPseudoIdViewTransitionImagePair: {
      static const base::NoDestructor<QualifiedName> transition_image_wrapper(
          AtomicString::FromLiteral<"::view-transition-image-pair">());
      return *transition_image_wrapper;
    }
    case kPseudoIdViewTransitionNew: {
      static const base::NoDestructor<QualifiedName> transition_incoming_image(
          AtomicString::FromLiteral<"::view-transition-new">());
      return *transition_incoming_image;
    }
    case kPseudoIdViewTransitionOld: {
      static const base::NoDestructor<QualifiedName> transition_outgoing_image(
          AtomicString::FromLiteral<"::view-transition-old">());
      return *transition_outgoing_image;
    }
    case kPseudoIdSkeleton: {
      static const base::NoDestructor<QualifiedName> skeleton(
          AtomicString::FromLiteral<"::skeleton">());
      return *skeleton;
    }
    default:
      NOTREACHED();
  }
}

AtomicString PseudoElement::PseudoElementNameForEvents(Element* element) {
  DCHECK(element);
  auto pseudo_id = element->GetPseudoIdForStyling();

  switch (pseudo_id) {
    case kPseudoIdNone:
      return g_null_atom;
    case kPseudoIdViewTransitionGroup:
    case kPseudoIdViewTransitionGroupChildren:
    case kPseudoIdViewTransitionImagePair:
    case kPseudoIdViewTransitionNew:
    case kPseudoIdViewTransitionOld: {
      auto* pseudo = To<ViewTransitionPseudoElementBase>(element);
      DCHECK(pseudo);
      StringBuilder builder;
      builder.Append(PseudoElementTagName(pseudo_id).LocalName());
      builder.Append("(");
      if (pseudo->is_generated_name_) {
        builder.Append("match-element");
      } else {
        builder.Append(pseudo->view_transition_name());
      }
      builder.Append(")");
      return AtomicString(builder.ReleaseString());
    }
    default:
      break;
  }
  return PseudoElementTagName(pseudo_id).LocalName();
}

PseudoId PseudoElement::GetPseudoIdForStyling() const {
  return ResolvePseudoIdAlias(pseudo_id_);
}

std::pair<PseudoId, AtomicString>
PseudoElement::GetSelectorPseudoIdAndArgument() const {
  return {GetPseudoIdForStyling(), GetPseudoArgument()};
}

bool PseudoElement::IsWebExposed(PseudoId pseudo_id, const Node* parent) {
  switch (pseudo_id) {
    case kPseudoIdMarker:
      if (parent && parent->IsPseudoElement())
        return RuntimeEnabledFeatures::CSSMarkerNestedPseudoElementEnabled();
      return true;
    case kPseudoIdOverscrollAreaParent:
      return false;
    default:
      return true;
  }
}

PseudoElement::PseudoElement(Element* parent,
                             PseudoId pseudo_id,
                             const AtomicString& pseudo_argument)
    : Element(PseudoElementTagName(ResolvePseudoIdAlias(pseudo_id)),
              &parent->GetDocument(),
              kCreateElement),
      pseudo_argument_(pseudo_argument),
      pseudo_id_(pseudo_id) {
  DCHECK_NE(pseudo_id, kPseudoIdNone);
  parent->GetTreeScope().AdoptIfNeeded(*this);
  SetParentNode(parent);
  SetHasCustomStyleCallbacks();
  if ((pseudo_id == kPseudoIdBefore || pseudo_id == kPseudoIdAfter) &&
      parent->HasTagName(html_names::kInputTag)) {
    UseCounter::Count(parent->GetDocument(),
                      WebFeature::kPseudoBeforeAfterForInputElement);
    if (HTMLInputElement* input = DynamicTo<HTMLInputElement>(parent)) {
      if (input->FormControlType() == FormControlType::kInputDate ||
          input->FormControlType() == FormControlType::kInputDatetimeLocal ||
          input->FormControlType() == FormControlType::kInputMonth ||
          input->FormControlType() == FormControlType::kInputWeek ||
          input->FormControlType() == FormControlType::kInputTime) {
        UseCounter::Count(
            parent->GetDocument(),
            WebFeature::kPseudoBeforeAfterForDateTimeInputElement);
      }
    }
  }
}

const ComputedStyle* PseudoElement::CustomStyleForLayoutObject(
    const StyleRecalcContext& style_recalc_context) {
  // This method is not used for highlight pseudos that require an
  // originating element.
  DCHECK(!IsHighlightPseudoElement(pseudo_id_));
  Element* parent = ParentOrShadowHostElement();
  // second condition is to temporary fix nested ::marker
  // on ::before and ::after when they are declared as display: list-item,
  // so that we don't lose e.g. list-style-type property.
  // TODO(373478544): remove second condition, once the flag is
  // flipped.
  if (RuntimeEnabledFeatures::CSSNestedPseudoElementsEnabled() ||
      (IsMarkerPseudoElement() && parentElement()->IsPseudoElement())) {
    return StyleForPseudoElement(
        style_recalc_context,
        StyleRequest(kPseudoIdNone, parent->GetComputedStyle(),
                     /* originating_element_style */ nullptr,
                     pseudo_argument_));
  }
  return parent->StyleForPseudoElement(
      style_recalc_context,
      StyleRequest(GetPseudoIdForStyling(), parent->GetComputedStyle(),
                   /* originating_element_style */ nullptr, pseudo_argument_));
}

// static
bool PseudoElement::IsLayoutSiblingOfOriginatingElement(
    const Element& originating_element,
    PseudoId pseudo_id) {
  const Element* element = &originating_element;
  if (const auto* pseudo = DynamicTo<PseudoElement>(element)) {
    element = pseudo->parentElement();
  }
  CHECK(element);
  if (element->IsDocumentElement()) {
    return pseudo_id == kPseudoIdSkeleton;
  }
  return pseudo_id == kPseudoIdScrollButtonBlockStart ||
         pseudo_id == kPseudoIdScrollButtonInlineStart ||
         pseudo_id == kPseudoIdScrollButtonBlockEnd ||
         pseudo_id == kPseudoIdScrollButtonInlineEnd ||
         pseudo_id == kPseudoIdScrollButton ||
         pseudo_id == kPseudoIdScrollMarkerGroup ||
         pseudo_id == kPseudoIdScrollMarkerGroupAfter ||
         pseudo_id == kPseudoIdScrollMarkerGroupBefore ||
         pseudo_id == kPseudoIdInterestButton;
}

bool PseudoElement::IsLayoutSiblingOfOriginatingElement() const {
  if (Element* parent = parentElement()) {
    return IsLayoutSiblingOfOriginatingElement(*parent, GetPseudoId());
  }
  return false;
}

const ComputedStyle* PseudoElement::AdjustedLayoutStyle(
    const ComputedStyle& style,
    const ComputedStyle& layout_parent_style) {
  if (style.Display() == EDisplay::kContents) {
    // For display:contents we should not generate a box, but we generate a non-
    // observable inline box for pseudo-elements to be able to locate the
    // anonymous layout objects for generated content during DetachLayoutTree().
    ComputedStyleBuilder builder =
        GetDocument()
            .GetStyleResolver()
            .CreateComputedStyleBuilderInheritingFrom(style);
    builder.SetContent(style.GetContentData());
    builder.SetBaseTextDecorationData(style.AppliedTextDecorationData());
    builder.SetDisplay(EDisplay::kInline);
    builder.SetStyleType(GetPseudoIdForStyling());
    return builder.TakeStyle();
  }

  return nullptr;
}

const ContentData* PseudoElement::GetContentData() const {
  if (ContentData* content_data = GetAltContentData()) {
    return content_data;
  }
  if (const ComputedStyle* style = GetComputedStyle()) {
    return style->GetContentData();
  }
  return nullptr;
}

ContentData* PseudoElement::CreateMutableAltContentDataForCountersIfNeeded() {
  if (ContentData* content_data = GetAltContentData()) {
    return content_data;
  }
  const ComputedStyle* style = GetComputedStyle();
  if (!style) {
    return nullptr;
  }
  const ContentData* style_content = style->GetContentData();
  if (!style_content || !style_content->HasAltCounterContent()) {
    return nullptr;
  }
  ContentData* content_data = style_content->Clone();
  SetAltContentData(content_data);
  return content_data;
}

void PseudoElement::Dispose() {
  DCHECK(ParentOrShadowHostElement());

  probe::PseudoElementDestroyed(this);

  DCHECK(!nextSibling());
  DCHECK(!previousSibling());

  if (const ComputedStyle* style = GetComputedStyle()) {
    if (style->GetCounterDirectives() || style->ContainsStyle() ||
        PseudoElementStylesAffectCounters()) {
      GetDocument().GetStyleEngine().MarkCountersDirty();
    }
  }

  if (pseudo_id_ == kPseudoIdSkeleton) {
    if (ShadowRoot* shadow_root = GetShadowRoot()) {
      shadow_root->RemoveChildren();
      shadow_root->RemovedFrom(*this);
    }
  }

  DetachLayoutTree();
  Element* parent = ParentOrShadowHostElement();
  if (LocalFrame* frame = GetDocument().GetFrame()) {
    frame->GetEventHandler().HandlePseudoElementRemoval(*this);
  }

  GetDocument().AdoptIfNeeded(*this);
  SetParentNode(nullptr);
  RemovedFrom(*parent);
}

PseudoElement::AttachLayoutTreeScope::AttachLayoutTreeScope(
    PseudoElement* element,
    const AttachContext& attach_context)
    : element_(element) {
  const ComputedStyle* style = element->GetComputedStyle();
  const LayoutObject* parent = attach_context.parent;
  if (!style || !parent) {
    return;
  }
  if (const ComputedStyle* adjusted_style =
          element->AdjustedLayoutStyle(*style, parent->Style())) {
    original_style_ = style;
    element->SetComputedStyle(adjusted_style);
  }
}

PseudoElement::AttachLayoutTreeScope::~AttachLayoutTreeScope() {
  if (original_style_)
    element_->SetComputedStyle(std::move(original_style_));
}

void PseudoElement::AttachLayoutTree(AttachContext& context) {
  DCHECK(!GetLayoutObject());

  // The backdrop generated for an element in the overscroll area is the first
  // child of the corresponding ::-internal-overscroll-area-parent:
  //
  // - #container
  //   - ::-internal-overscroll-area-parent
  //     - ::backdrop
  //     - #item
  if (pseudo_id_ == kPseudoIdBackdrop) {
    Element& originating = UltimateOriginatingElement();
    if (!originating.IsInTopLayer()) {
      if (PseudoElement* overscroll_parent =
              originating.GetPseudoElement(kPseudoIdOverscrollAreaParent)) {
        CHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
            GetExecutionContext()));
        if (context.parent != overscroll_parent->GetLayoutObject()) {
          AttachContext redirected_context(context);
          redirected_context.parent = overscroll_parent->GetLayoutObject();
          redirected_context.previous_in_flow = nullptr;
          redirected_context.next_sibling = originating.GetLayoutObject();
          redirected_context.next_sibling_valid = true;
          AttachLayoutTree(redirected_context);
          return;
        }
      }
    }
  }

  // Some elements may have 'display: list-item' but not be list items.
  // Do not create a layout object for the ::marker in that case.
  if (pseudo_id_ == kPseudoIdMarker) {
    LayoutObject* originating_layout = parentNode()->GetLayoutObject();
    if (!originating_layout || !originating_layout->IsListItem()) {
      const LayoutObject* layout_object = GetLayoutObject();
      if (layout_object) {
        context.counters_context.EnterObject(*layout_object);
      }
      Node::AttachLayoutTree(context);
      if (layout_object) {
        context.counters_context.LeaveObject(*layout_object);
      }
      return;
    }
  }

  {
    AttachLayoutTreeScope scope(this, context);
    Element::AttachLayoutTree(context);
  }
  LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object)
    return;

  context.counters_context.EnterObject(*layout_object);

  // This is to ensure that bypassing the CanHaveGeneratedChildren() check in
  // LayoutTreeBuilderForElement::CreateLayoutObject() does not result in
  // the backdrop pseudo-element's layout object becoming the child of a layout
  // object that doesn't allow children.
  DCHECK(layout_object->Parent());
  DCHECK(CanHaveGeneratedChildren(*layout_object->Parent()));

  const ComputedStyle& style = layout_object->Style();
  switch (GetPseudoId()) {
    case kPseudoIdMarker: {
      if (ListMarker* marker = ListMarker::Get(layout_object))
        marker->UpdateMarkerContentIfNeeded(*layout_object);
      if (style.ContentBehavesAsNormal()) {
        context.counters_context.LeaveObject(*layout_object);
        return;
      }
      break;
    }
    case kPseudoIdScrollButtonBlockStart:
    case kPseudoIdScrollButtonInlineStart:
    case kPseudoIdScrollButtonInlineEnd:
    case kPseudoIdScrollButtonBlockEnd:
      if (style.ContentBehavesAsNormal()) {
        context.counters_context.LeaveObject(*layout_object);
        return;
      }
      break;
    case kPseudoIdCheckMark:
    case kPseudoIdBefore:
    case kPseudoIdAfter:
    case kPseudoIdExpandIcon:
    case kPseudoIdPickerIcon:
    case kPseudoIdInterestButton:
    case kPseudoIdScrollMarker:
      break;
    default: {
      context.counters_context.LeaveObject(*layout_object);
      return;
    }
  }

  DCHECK(CanGenerateContent());
  DCHECK(!style.ContentBehavesAsNormal());
  DCHECK(!style.ContentPreventsBoxGeneration());

  const ContentData* style_content = style.GetContentData();
  const bool has_alt_counter = style_content->HasAltCounterContent();

  ContentData* mutable_content = nullptr;
  if (has_alt_counter) {
    mutable_content = style_content->Clone();
    SetAltContentData(mutable_content);
    if (context.counters_context.AttachmentRootIsDocumentElement()) {
      for (ContentData* content = mutable_content; content;
           content = content->Next()) {
        if (auto* alt_counter_data =
                DynamicTo<AltCounterContentData>(content)) {
          alt_counter_data->UpdateText(context.counters_context,
                                       GetDocument().GetStyleEngine(),
                                       *layout_object);
        }
      }
    } else {
      GetDocument().GetStyleEngine().MarkCountersDirty();
    }
  } else {
    if (GetAltContentData()) {
      SetAltContentData(nullptr);
    }
  }

  const ContentData* content_for_layout =
      mutable_content ? mutable_content : style_content;

  for (const ContentData* content = content_for_layout; content;
       content = content->Next()) {
    if (content->IsAltText() || content->IsAltCounter()) {
      continue;
    }
    LayoutObject* child = content->CreateLayoutObject(*layout_object);
    if (layout_object->IsChildAllowed(child, style)) {
      layout_object->AddChild(child);
      if (child->IsQuote()) {
        StyleContainmentScopeTree& tree =
            GetDocument().GetStyleEngine().EnsureStyleContainmentScopeTree();
        StyleContainmentScope* scope =
            tree.FindOrCreateEnclosingScopeForElement(*this);
        scope->AttachItem(*To<LayoutQuote>(child));
        tree.UpdateOutermostDirtyScope(scope, GetDocument());
      }
      if (auto* layout_counter = DynamicTo<LayoutCounter>(child)) {
        if (context.counters_context.AttachmentRootIsDocumentElement()) {
          Vector<int> counter_values =
              context.counters_context.GetCounterValues(
                  *layout_object, layout_counter->Identifier(),
                  layout_counter->Separator().IsNull());
          layout_counter->UpdateCounter(std::move(counter_values));
        } else {
          GetDocument().GetStyleEngine().MarkCountersDirty();
        }
      }
    } else {
      child->Destroy();
    }
  }
  context.counters_context.LeaveObject(*layout_object);
}

bool PseudoElement::CanGenerateContent() const {
  switch (GetPseudoIdForStyling()) {
    case kPseudoIdMarker:
    case kPseudoIdCheckMark:
    case kPseudoIdBefore:
    case kPseudoIdAfter:
    case kPseudoIdExpandIcon:
    case kPseudoIdPickerIcon:
    case kPseudoIdInterestButton:
    case kPseudoIdScrollMarker:
    case kPseudoIdScrollMarkerGroup:
    case kPseudoIdScrollButtonBlockStart:
    case kPseudoIdScrollButtonInlineStart:
    case kPseudoIdScrollButtonInlineEnd:
    case kPseudoIdScrollButtonBlockEnd:
      return true;
    default:
      return false;
  }
}

bool PseudoElement::LayoutObjectIsNeeded(const DisplayStyle& style) const {
  return PseudoElementLayoutObjectIsNeeded(GetPseudoId(), style,
                                           parentElement());
}

// Keep in sync with CanGeneratePseudoElement.
bool PseudoElement::CanHaveNestedPseudoElement() const {
  switch (GetPseudoId()) {
    case kPseudoIdBefore:
    case kPseudoIdAfter:
    case kPseudoIdColumn:
      return true;
    default:
      return false;
  }
}

// Keep in sync with CanHaveNestedPseudoElement.
// static
bool PseudoElement::CanGeneratePseudoElement(PseudoId parent_pseudo_id,
                                             PseudoId pseudo_id) {
  switch (parent_pseudo_id) {
    case kPseudoIdBefore:
    case kPseudoIdAfter:
      return pseudo_id == kPseudoIdMarker;
    case kPseudoIdColumn:
      return pseudo_id == kPseudoIdScrollMarker;
    case kPseudoIdViewTransition:
      return pseudo_id == kPseudoIdViewTransitionGroup;
    case kPseudoIdViewTransitionGroup:
      return pseudo_id == kPseudoIdViewTransitionImagePair ||
             pseudo_id == kPseudoIdViewTransitionGroupChildren;
    case kPseudoIdViewTransitionGroupChildren:
      return pseudo_id == kPseudoIdViewTransitionGroup;
    case kPseudoIdViewTransitionImagePair:
      return pseudo_id == kPseudoIdViewTransitionOld ||
             pseudo_id == kPseudoIdViewTransitionNew;
    default:
      return false;
  }
}

bool PseudoElement::CanGeneratePseudoElement(PseudoId pseudo_id) const {
  if (!CanGeneratePseudoElement(GetPseudoId(), pseudo_id)) {
    return false;
  }
  return Element::CanGeneratePseudoElement(pseudo_id);
}

Node* PseudoElement::InnerNodeForHitTesting() {
  Node* parent = ParentOrShadowHostNode();
  if (parent && parent->IsPseudoElement())
    return To<PseudoElement>(parent)->InnerNodeForHitTesting();
  return parent;
}

bool PseudoElement::SupportsHitTesting() const {
  // Returns true for pseudo-elements that should participate in hit testing.
  // This gates whether the pseudo appears via InnerPossiblyPseudoElement().
  // Event targeting (which pseudo keeps event.RawTarget vs resolves to
  // originating) is determined by HasActivationBehavior() in
  // EventTargetRespectingTargetRules.
  switch (pseudo_id_) {
    case kPseudoIdBackdrop:
      if (RuntimeEnabledFeatures::CSSPseudoElementBackdropEnabled()) {
        return true;
      }
      if (isConnected() &&
          UltimateOriginatingElement().IsValidOverscrollArea()) {
        DCHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
            GetExecutionContext()));
        return true;
      }
      return false;
    case kPseudoIdBefore:
    case kPseudoIdAfter:
    case kPseudoIdMarker:
      return RuntimeEnabledFeatures::PseudoElementsHitTestableEnabled();
    case kPseudoIdInterestButton:
    case kPseudoIdScrollMarker:
    case kPseudoIdScrollMarkerGroupBefore:
    case kPseudoIdScrollMarkerGroupAfter:
    case kPseudoIdScrollButtonBlockStart:
    case kPseudoIdScrollButtonInlineStart:
    case kPseudoIdScrollButtonInlineEnd:
    case kPseudoIdScrollButtonBlockEnd:
      return true;
    case kPseudoIdViewTransition:
    case kPseudoIdViewTransitionGroup:
    case kPseudoIdViewTransitionImagePair:
    case kPseudoIdViewTransitionOld:
    case kPseudoIdViewTransitionNew:
      return RuntimeEnabledFeatures::CSSPseudoElementViewTransitionsEnabled();
    default:
      return false;
  }
}

void PseudoElement::AccessKeyAction(
    SimulatedClickCreationScope creation_scope) {
  // If this is a pseudo-element with activation behavior such as a
  // ::scroll-marker or ::scroll-button, we should invoke it.
  if (HasActivationBehavior()) {
    DispatchSimulatedClick(nullptr, creation_scope);
    return;
  }

  // Even though regular pseudo-elements can't use the accesskey attribute,
  // assistive tech can still attempt to interact with pseudo-elements if
  // they are in the AX tree (usually due to their text/image content).
  // Just pass this request to the originating element.
  UltimateOriginatingElement().AccessKeyAction(creation_scope);
}

Element& PseudoElement::UltimateOriginatingElement() const {
  auto* parent = parentElement();

  while (parent && parent->IsPseudoElement())
    parent = parent->parentElement();

  // Should not invoke this method on disposed pseudo-elements.
  CHECK(parent);
  return *parent;
}

CascadeFilter PseudoElement::GetCascadeFilter() const {
  // Disposed pseudo-elements have no originating element (e.g. an animation
  // may still reference a disposed pseudo-element target).
  const Element* parent = parentElement();
  while (parent && parent->IsPseudoElement()) {
    parent = parent->parentElement();
  }
  return parent ? parent->GetCascadeFilter() : CascadeFilter();
}

bool PseudoElementLayoutObjectIsNeeded(PseudoId pseudo_id,
                                       const ComputedStyle* pseudo_style,
                                       const Element* originating_element) {
  if (!pseudo_style)
    return false;
  return PseudoElementLayoutObjectIsNeeded(
      pseudo_id, pseudo_style->GetDisplayStyle(), originating_element);
}

bool PseudoElementLayoutObjectIsNeeded(PseudoId pseudo_id,
                                       const DisplayStyle& pseudo_style,
                                       const Element* originating_element) {
  if (pseudo_style.Display() == EDisplay::kNone) {
    return false;
  }
  switch (pseudo_id) {
    case kPseudoIdFirstLetter:
    case kPseudoIdScrollMarkerGroupBefore:
    case kPseudoIdScrollMarkerGroupAfter:
    case kPseudoIdBackdrop:
    case kPseudoIdViewTransition:
    case kPseudoIdViewTransitionGroup:
    case kPseudoIdViewTransitionGroupChildren:
    case kPseudoIdViewTransitionImagePair:
    case kPseudoIdViewTransitionNew:
    case kPseudoIdViewTransitionOld:
    case kPseudoIdColumn:
    case kPseudoIdOverscrollAreaParent:
    case kPseudoIdSkeleton:
      return true;
    case kPseudoIdCheckMark:
    case kPseudoIdBefore:
    case kPseudoIdAfter:
    case kPseudoIdExpandIcon:
    case kPseudoIdPickerIcon:
    case kPseudoIdInterestButton:
      return !pseudo_style.ContentPreventsBoxGeneration();
    case kPseudoIdScrollMarker:
    case kPseudoIdScrollButtonBlockStart:
    case kPseudoIdScrollButtonInlineStart:
    case kPseudoIdScrollButtonInlineEnd:
    case kPseudoIdScrollButtonBlockEnd:
      return !pseudo_style.ContentBehavesAsNormal();
    case kPseudoIdMarker: {
      if (!pseudo_style.ContentBehavesAsNormal()) {
        return !pseudo_style.ContentPreventsBoxGeneration();
      }
      const ComputedStyle* parent_style =
          originating_element->GetComputedStyle();
      return parent_style && (parent_style->ListStyleType() ||
                              parent_style->GeneratesMarkerImage());
    }
    default:
      NOTREACHED();
  }
}

bool PseudoElement::IsInertRoot() const {
  // ::picker-icon and its descendants should not be included in the
  // accessibility tree.
  return pseudo_id_ == kPseudoIdPickerIcon;
}

void PseudoElement::RetargetAnimations() {
  Element& originating_element = UltimateOriginatingElement();
  originating_element.GetDocument()
      .GetDocumentAnimations()
      .RetargetAnimationsForPseudoElement(this);
}

void PseudoElement::DefaultEventHandler(Event& event) {
  if (event.type() == event_type_names::kClick && !event.DefaultHandled() &&
      GetPseudoId() == kPseudoIdBackdrop && isConnected()) {
    if (Element* container =
            UltimateOriginatingElement().GetOverscrollContainer()) {
      DCHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
          GetExecutionContext()));
      if (auto* tracker = container->GetOverscrollAreaTracker()) {
        tracker->CloseAllAreas();
        event.SetDefaultHandled();
      }
    }
  }
  Element::DefaultEventHandler(event);
}

}  // namespace blink
