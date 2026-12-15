/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/parser/html_element_stack.h"

#include <ranges>

#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/mathml/mathml_element.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

using HTMLTag = html_names::HTMLTag;

namespace {

inline bool IsScopeMarkerTag(const HTMLTag& tag) {
  if (tag == HTMLTag::kCaption || tag == HTMLTag::kApplet ||
      tag == HTMLTag::kHTML || tag == HTMLTag::kMarquee ||
      tag == HTMLTag::kObject || tag == HTMLTag::kTable ||
      tag == HTMLTag::kTd || tag == HTMLTag::kTemplate || tag == HTMLTag::kTh ||
      tag == HTMLTag::kSelect) {
    return true;
  }
  return false;
}

inline bool IsRootNode(HTMLStackItem* item) {
  return item->IsDocumentFragmentNode() ||
         item->HasTagName(html_names::kHTMLTag);
}

inline bool IsScopeMarkerNonHTML(HTMLStackItem* item) {
  return item->IsDocumentFragmentNode() ||
         item->HasTagName(mathml_names::kMiTag) ||
         item->HasTagName(mathml_names::kMoTag) ||
         item->HasTagName(mathml_names::kMnTag) ||
         item->HasTagName(mathml_names::kMsTag) ||
         item->HasTagName(mathml_names::kMtextTag) ||
         item->HasTagName(mathml_names::kAnnotationXmlTag) ||
         item->HasTagName(svg_names::kForeignObjectTag) ||
         item->HasTagName(svg_names::kDescTag) ||
         item->HasTagName(svg_names::kTitleTag);
}

inline bool IsScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    return IsScopeMarkerTag(item->GetHTMLTag()) ||
           item->IsDocumentFragmentNode();
  }
  return IsScopeMarkerNonHTML(item);
}

inline bool IsListItemScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    return IsScopeMarkerTag(item->GetHTMLTag()) ||
           item->IsDocumentFragmentNode() ||
           item->GetHTMLTag() == HTMLTag::kOl ||
           item->GetHTMLTag() == HTMLTag::kUl;
  }
  return IsScopeMarkerNonHTML(item);
}

inline bool IsTableScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    switch (item->GetHTMLTag()) {
      case HTMLTag::kHTML:
      case HTMLTag::kTable:
      case HTMLTag::kTemplate:
        return true;
      default:
        break;
    }
  }
  return item->IsDocumentFragmentNode();
}

inline bool IsTableBodyScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    switch (item->GetHTMLTag()) {
      case HTMLTag::kHTML:
      case HTMLTag::kTbody:
      case HTMLTag::kTfoot:
      case HTMLTag::kThead:
      case HTMLTag::kTemplate:
        return true;
      default:
        break;
    }
  }
  return item->IsDocumentFragmentNode();
}

inline bool IsTableRowScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    switch (item->GetHTMLTag()) {
      case HTMLTag::kHTML:
      case HTMLTag::kTr:
      case HTMLTag::kTemplate:
        return true;
      default:
        break;
    }
  }
  return item->IsDocumentFragmentNode();
}

inline bool IsForeignContentScopeMarker(const HTMLStackItem* item) {
  return item->IsInHTMLNamespace() ||
         HTMLElementStack::IsMathMLTextIntegrationPoint(item) ||
         HTMLElementStack::IsHTMLIntegrationPoint(item);
}

inline bool IsButtonScopeMarker(HTMLStackItem* item) {
  if (item->IsHTMLNamespace()) {
    return IsScopeMarkerTag(item->GetHTMLTag()) ||
           item->IsDocumentFragmentNode() ||
           item->GetHTMLTag() == HTMLTag::kButton;
  }
  return IsScopeMarkerNonHTML(item);
}

inline bool IsHTMLPElement(HTMLStackItem* item) {
  return item->IsHTMLNamespace() && item->GetHTMLTag() == HTMLTag::kP;
}

}  // namespace

HTMLElementStack::HTMLElementStack() = default;

bool HTMLElementStack::HasOnlyOneElement() const {
  return !TopStackItem()->NextItemInStack();
}

bool HTMLElementStack::SecondElementIsHTMLBodyElement() const {
  // This is used the fragment case of <body> and <frameset> in the "in body"
  // insertion mode.
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#parsing-main-inbody
  DCHECK(root_node_);
  // If we have a body element, it must always be the second element on the
  // stack, as we always start with an html element, and any other element
  // would cause the implicit creation of a body element.
  return !!body_element_;
}

void HTMLElementStack::PopHTMLHeadElement() {
  DCHECK_EQ(Top(), head_element_);
  head_element_ = nullptr;
  PopCommon();
}

void HTMLElementStack::PopHTMLBodyElement() {
  DCHECK_EQ(Top(), body_element_);
  body_element_ = nullptr;
  PopCommon();
}

void HTMLElementStack::PopAll() {
  root_node_ = nullptr;
  head_element_ = nullptr;
  body_element_ = nullptr;
  open_templates_.clear();
  stack_depth_ = 0;
  while (top_) {
    Node& node = *TopNode();
    auto* element = DynamicTo<Element>(node);
    if (element) {
      element->FinishParsingChildren();
      if (auto* select = DynamicTo<HTMLSelectElement>(node))
        select->SetBlocksFormSubmission(true);
    }
    top_ = top_->ReleaseNextItemInStack();
  }
}

void HTMLElementStack::Pop() {
  DCHECK(TopStackItem()->GetHTMLTag() != HTMLTag::kHead ||
         !TopStackItem()->IsHTMLNamespace());
  PopCommon();
}

void HTMLElementStack::PopUntil(html_names::HTMLTag tag) {
  // kUnknown by itself is not enough to uniquely identify a tag. This code
  // should only be called with HTMLTags other than kUnknown.
  DCHECK_NE(tag, HTMLTag::kUnknown);
  while (!TopStackItem()->IsHTMLNamespace() ||
         TopStackItem()->GetHTMLTag() != tag) {
    // pop() will ASSERT if a <body>, <head> or <html> will be popped.
    Pop();
  }
}

void HTMLElementStack::PopUntilPopped(html_names::HTMLTag tag) {
  PopUntil(tag);
  Pop();
}

void HTMLElementStack::PopUntilNumberedHeaderElementPopped() {
  while (!TopStackItem()->IsNumberedHeaderElement())
    Pop();
  Pop();
}

void HTMLElementStack::PopUntil(Element* element) {
  while (Top() != element)
    Pop();
}

void HTMLElementStack::PopUntilPopped(Element* element) {
  PopUntil(element);
  Pop();
}

void HTMLElementStack::PopUntilTableScopeMarker() {
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#clear-the-stack-back-to-a-table-context
  while (!IsTableScopeMarker(TopStackItem()))
    Pop();
}

void HTMLElementStack::PopUntilTableBodyScopeMarker() {
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#clear-the-stack-back-to-a-table-body-context
  while (!IsTableBodyScopeMarker(TopStackItem()))
    Pop();
}

void HTMLElementStack::PopUntilTableRowScopeMarker() {
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#clear-the-stack-back-to-a-table-row-context
  while (!IsTableRowScopeMarker(TopStackItem()))
    Pop();
}

namespace {

template <typename T>
bool IsMathMLTextIntegrationPointImpl(const T& node) {
  return node.HasTagName(mathml_names::kMiTag) ||
         node.HasTagName(mathml_names::kMoTag) ||
         node.HasTagName(mathml_names::kMnTag) ||
         node.HasTagName(mathml_names::kMsTag) ||
         node.HasTagName(mathml_names::kMtextTag);
}

const AtomicString& GetEncodingAttribute(const HTMLStackItem& item) {
  const Attribute* attr = item.GetAttributeItem(mathml_names::kEncodingAttr);
  return attr ? attr->Value() : g_null_atom;
}

const AtomicString& GetEncodingAttribute(const Element& element) {
  return element.FastGetAttribute(mathml_names::kEncodingAttr);
}

template <typename T>
bool IsHTMLIntegrationPointImpl(const T& node) {
  if (node.HasTagName(mathml_names::kAnnotationXmlTag)) {
    const AtomicString& encoding = GetEncodingAttribute(node);
    return encoding &&
           (EqualIgnoringAsciiCase(encoding, "text/html") ||
            EqualIgnoringAsciiCase(encoding, "application/xhtml+xml"));
  }
  return node.HasTagName(svg_names::kForeignObjectTag) ||
         node.HasTagName(svg_names::kDescTag) ||
         node.HasTagName(svg_names::kTitleTag);
}

}  // namespace

// http://www.whatwg.org/specs/web-apps/current-work/multipage/tree-construction.html#mathml-text-integration-point
// static
bool HTMLElementStack::IsMathMLTextIntegrationPoint(const HTMLStackItem* item) {
  if (!item->IsElementNode())
    return false;
  return IsMathMLTextIntegrationPointImpl(*item);
}

// static
bool HTMLElementStack::IsMathMLTextIntegrationPoint(const Element& element) {
  return IsMathMLTextIntegrationPointImpl(element);
}

// http://www.whatwg.org/specs/web-apps/current-work/multipage/tree-construction.html#html-integration-point
// static
bool HTMLElementStack::IsHTMLIntegrationPoint(const HTMLStackItem* item) {
  if (!item->IsElementNode())
    return false;
  return IsHTMLIntegrationPointImpl(*item);
}

// static
bool HTMLElementStack::IsHTMLIntegrationPoint(const Element& element) {
  return IsHTMLIntegrationPointImpl(element);
}

const HTMLStackItem* HTMLElementStack::ForeignContentScopeMarker() const {
  for (const HTMLStackItem* item = top_; item; item = item->NextItemInStack()) {
    if (IsForeignContentScopeMarker(item)) {
      return item;
    }
  }
  return nullptr;
}

void HTMLElementStack::PopUntilForeignContentScopeMarker() {
  while (!IsForeignContentScopeMarker(TopStackItem()))
    Pop();
}

void HTMLElementStack::PushRootNode(HTMLStackItem* root_item) {
  DCHECK(root_item->IsDocumentFragmentNode());
  PushRootNodeCommon(root_item);
}

void HTMLElementStack::PushHTMLHtmlElement(HTMLStackItem* item) {
  DCHECK(item->HasTagName(html_names::kHTMLTag));
  PushRootNodeCommon(item);
}

void HTMLElementStack::PushRootNodeCommon(HTMLStackItem* root_item) {
  DCHECK(!top_);
  DCHECK(!root_node_);
  root_node_ = root_item->GetNode();
  PushCommon(root_item);
}

void HTMLElementStack::PushHTMLHeadElement(HTMLStackItem* item) {
  DCHECK(item->HasTagName(html_names::kHeadTag));
  DCHECK(!head_element_);
  head_element_ = item->GetElement();
  PushCommon(item);
}

void HTMLElementStack::PushHTMLBodyElement(HTMLStackItem* item) {
  DCHECK(item->HasTagName(html_names::kBodyTag));
  DCHECK(!body_element_);
  body_element_ = item->GetElement();
  PushCommon(item);
}

void HTMLElementStack::Push(HTMLStackItem* item) {
  DCHECK(!item->HasTagName(html_names::kHTMLTag));
  DCHECK(!item->HasTagName(html_names::kHeadTag));
  DCHECK(!item->HasTagName(html_names::kBodyTag));
  DCHECK(root_node_);
  PushCommon(item);
}

void HTMLElementStack::InsertAbove(HTMLStackItem* item,
                                   HTMLStackItem* item_below) {
  DCHECK(!item->NextItemInStack());
  DCHECK(item);
  DCHECK(item_below);
  DCHECK(top_);
  DCHECK(!item->HasTagName(html_names::kHTMLTag));
  DCHECK(!item->HasTagName(html_names::kHeadTag));
  DCHECK(!item->HasTagName(html_names::kBodyTag));
  DCHECK(!item->MatchesHTMLTag(HTMLTag::kTemplate));
  DCHECK(root_node_);
  if (item_below == top_) {
    Push(item);
    return;
  }

  HeapVector<Member<HTMLStackItem>> items_above;
  for (HTMLStackItem* item_above = top_.Get(); item_above;
       item_above = item_above->NextItemInStack()) {
    items_above.push_back(item_above);
    if (item_above->NextItemInStack() != item_below) {
      continue;
    }

    stack_depth_++;
    item->SetNextItemInStack(item_above->ReleaseNextItemInStack());
    item_above->SetNextItemInStack(item);
    items_above.push_back(item);
    UpdatePElementInButtonScope(items_above);
    item->GetElement()->BeginParsingChildren();
    return;
  }
  NOTREACHED();
}

void HTMLElementStack::RemoveHTMLHeadElement(Element* element) {
  DCHECK_EQ(head_element_, element);
  if (top_->GetElement() == element) {
    PopHTMLHeadElement();
    return;
  }
  head_element_ = nullptr;
  RemoveNonTopCommon(element);
}

void HTMLElementStack::Remove(Element* element) {
  DCHECK(!IsA<HTMLHeadElement>(element));
  if (top_->GetElement() == element) {
    Pop();
    return;
  }
  RemoveNonTopCommon(element);
}

HTMLStackItem* HTMLElementStack::Find(Element* element) const {
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item->GetNode() == element) {
      return item;
    }
  }
  return nullptr;
}

HTMLStackItem* HTMLElementStack::Topmost(html_names::HTMLTag tag) const {
  // kUnknown by itself is not enough to uniquely identify a tag. This code
  // should only be called with HTMLTags other than kUnknown.
  DCHECK_NE(tag, HTMLTag::kUnknown);
  if (tag == HTMLTag::kTemplate) {
    return open_templates_.empty() ? nullptr : open_templates_.back().Get();
  }
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item->IsHTMLNamespace() && tag == item->GetHTMLTag()) {
      return item;
    }
  }
  return nullptr;
}

bool HTMLElementStack::Contains(Element* element) const {
  return !!Find(element);
}

template <bool isMarker(HTMLStackItem*)>
bool InScopeCommon(HTMLStackItem* top, html_names::HTMLTag tag) {
  // kUnknown by itself is not enough to uniquely identify a tag. This code
  // should only be called with HTMLTags other than kUnknown.
  DCHECK_NE(HTMLTag::kUnknown, tag);
  for (HTMLStackItem* item = top; item; item = item->NextItemInStack()) {
    if (tag == item->GetHTMLTag() && item->IsHTMLNamespace())
      return true;
    if (isMarker(item))
      return false;
  }
  NOTREACHED();  // <html> is always on the stack and is a scope marker.
}

// Like InScopeCommon above, but matches any of |tags| in a single walk of the
// stack instead of requiring one walk per tag.
template <bool isMarker(HTMLStackItem*)>
bool InScopeCommon(HTMLStackItem* top,
                   std::initializer_list<html_names::HTMLTag> tags) {
  // kUnknown by itself is not enough to uniquely identify a tag. This code
  // should only be called with HTMLTags other than kUnknown.
  for (html_names::HTMLTag tag : tags) {
    DCHECK_NE(HTMLTag::kUnknown, tag);
  }
  for (HTMLStackItem* item = top; item; item = item->NextItemInStack()) {
    if (item->IsHTMLNamespace()) {
      for (html_names::HTMLTag tag : tags) {
        if (tag == item->GetHTMLTag())
          return true;
      }
    }
    if (isMarker(item))
      return false;
  }
  NOTREACHED();  // <html> is always on the stack and is a scope marker.
}

bool HTMLElementStack::HasNumberedHeaderElementInScope() const {
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item->IsNumberedHeaderElement())
      return true;
    if (IsScopeMarker(item))
      return false;
  }
  NOTREACHED();  // <html> is always on the stack and is a scope marker.
}

bool HTMLElementStack::InScope(Element* target_element) const {
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item->GetNode() == target_element)
      return true;
    if (IsScopeMarker(item))
      return false;
  }
  NOTREACHED();  // <html> is always on the stack and is a scope marker.
}

bool HTMLElementStack::InScope(html_names::HTMLTag tag) const {
  return InScopeCommon<IsScopeMarker>(top_.Get(), tag);
}

bool HTMLElementStack::InListItemScope(html_names::HTMLTag tag) const {
  return InScopeCommon<IsListItemScopeMarker>(top_.Get(), tag);
}

bool HTMLElementStack::InTableScope(html_names::HTMLTag tag) const {
  return InScopeCommon<IsTableScopeMarker>(top_.Get(), tag);
}

bool HTMLElementStack::InTableScope(
    std::initializer_list<html_names::HTMLTag> tags) const {
  return InScopeCommon<IsTableScopeMarker>(top_.Get(), tags);
}

bool HTMLElementStack::InButtonScope(html_names::HTMLTag tag) const {
  if (tag == HTMLTag::kP) {
    return top_->has_p_element_in_button_scope_;
  }
  return InScopeCommon<IsButtonScopeMarker>(top_.Get(), tag);
}

bool HTMLElementStack::HasTemplateInHTMLScope() const {
  DCHECK_EQ(!open_templates_.empty(),
            InScopeCommon<IsRootNode>(top_.Get(), HTMLTag::kTemplate));
  return !open_templates_.empty();
}

Element* HTMLElementStack::HtmlElement() const {
  DCHECK(root_node_);
  return To<Element>(root_node_.Get());
}

Element* HTMLElementStack::BodyElement() const {
  DCHECK(body_element_);
  return body_element_.Get();
}

ContainerNode* HTMLElementStack::RootNode() const {
  DCHECK(root_node_);
  return root_node_.Get();
}

void HTMLElementStack::PushCommon(HTMLStackItem* item) {
  DCHECK(root_node_);

  if (RuntimeEnabledFeatures::HTMLParserTrackOpenElementsEnabled()) {
    if (auto* element = DynamicTo<Element>(item->GetNode())) {
      element->BeginParsingChildren();
    }
  }
  stack_depth_++;
  item->has_p_element_in_button_scope_ =
      IsHTMLPElement(item) || (!IsButtonScopeMarker(item) && top_ &&
                               top_->has_p_element_in_button_scope_);
  if (item->MatchesHTMLTag(HTMLTag::kTemplate)) {
    open_templates_.push_back(item);
  }
  item->SetNextItemInStack(top_.Release());
  top_ = item;
}

void HTMLElementStack::PopCommon() {
  DCHECK(!TopStackItem()->HasTagName(html_names::kHTMLTag));
  DCHECK(!TopStackItem()->HasTagName(html_names::kHeadTag) || !head_element_);
  DCHECK(!TopStackItem()->HasTagName(html_names::kBodyTag) || !body_element_);
  Top()->FinishParsingChildren();

  if (TopStackItem()->MatchesHTMLTag(HTMLTag::kTemplate)) {
    DCHECK_EQ(open_templates_.back(), TopStackItem());
    open_templates_.pop_back();
  }
  top_ = top_->ReleaseNextItemInStack();

  stack_depth_--;
}

void HTMLElementStack::RemoveNonTopCommon(Element* element) {
  DCHECK(!IsA<HTMLHtmlElement>(element));
  DCHECK(!IsA<HTMLBodyElement>(element));
  DCHECK(!IsA<HTMLTemplateElement>(element));
  DCHECK_NE(Top(), element);
  HeapVector<Member<HTMLStackItem>> items_above;
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    items_above.push_back(item);
    if (item->NextItemInStack()->GetElement() == element) {
      // FIXME: Is it OK to call finishParsingChildren()
      // when the children aren't actually finished?
      element->FinishParsingChildren();

      item->SetNextItemInStack(
          item->ReleaseNextItemInStack()->ReleaseNextItemInStack());
      stack_depth_--;
      UpdatePElementInButtonScope(items_above);
      return;
    }
  }
  NOTREACHED();
}

// `items_above` holds the stack items from `top_` down to the deepest item
// whose cached bit may be stale after a stack mutation. Items below the last
// entry are unaffected, since each item's bit only depends on the items below
// it, so recompute bottom-up from there.
void HTMLElementStack::UpdatePElementInButtonScope(
    const HeapVector<Member<HTMLStackItem>>& items_above) {
  for (const auto& it : std::views::reverse(items_above)) {
    HTMLStackItem* item = it.Get();
    HTMLStackItem* below = item->NextItemInStack();
    item->has_p_element_in_button_scope_ =
        IsHTMLPElement(item) || (!IsButtonScopeMarker(item) && below &&
                                 below->has_p_element_in_button_scope_);
  }
}

HTMLStackItem* HTMLElementStack::FurthestBlockForFormattingElement(
    Element* formatting_element) const {
  HTMLStackItem* furthest_block = nullptr;
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item->GetElement() == formatting_element) {
      return furthest_block;
    }
    if (item->IsSpecialNode()) {
      furthest_block = item;
    }
  }
  NOTREACHED();
}

void HTMLElementStack::Replace(HTMLStackItem* old_item,
                               HTMLStackItem* new_item) {
  DCHECK(old_item);
  DCHECK(new_item);
  DCHECK(!new_item->NextItemInStack());
  DCHECK(!old_item->MatchesHTMLTag(HTMLTag::kTemplate));
  DCHECK(!new_item->MatchesHTMLTag(HTMLTag::kTemplate));
  HTMLStackItem* previous_item = nullptr;
  HeapVector<Member<HTMLStackItem>> items_above;
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    if (item == old_item) {
      if (previous_item) {
        previous_item->ReleaseNextItemInStack();
        previous_item->SetNextItemInStack(new_item);
      }
      new_item->SetNextItemInStack(old_item->ReleaseNextItemInStack());
      items_above.push_back(new_item);
      UpdatePElementInButtonScope(items_above);
      if (RuntimeEnabledFeatures::HTMLParserTrackOpenElementsEnabled()) {
        // The new element takes the place of the old one on the stack, so the
        // old one is no longer being parsed.
        new_item->GetElement()->BeginParsingChildren();
        old_item->GetElement()->FinishParsingChildren();
      }
      return;
    }
    items_above.push_back(item);
    previous_item = item;
  }
  // This should only be called with items in the stack.
  NOTREACHED();
}

void HTMLElementStack::Trace(Visitor* visitor) const {
  visitor->Trace(top_);
  visitor->Trace(root_node_);
  visitor->Trace(head_element_);
  visitor->Trace(body_element_);
  visitor->Trace(open_templates_);
}

#ifndef NDEBUG

void HTMLElementStack::Show() {
  for (HTMLStackItem* item = top_.Get(); item; item = item->NextItemInStack()) {
    LOG(INFO) << *item->GetElement();
  }
}

#endif

}  // namespace blink
