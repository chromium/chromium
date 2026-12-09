/*
 * Copyright (c) 2009 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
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

#include "third_party/blink/renderer/core/editing/commands/replace_node_with_span_command.h"

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/editing/commands/editing_state.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

ReplaceNodeWithSpanCommand::ReplaceNodeWithSpanCommand(HTMLElement* element)
    : SimpleEditCommand(element->GetDocument()), element_to_replace_(element) {
  DCHECK(element_to_replace_);
}

static void SwapInNodePreservingAttributesAndChildren(
    HTMLElement* new_element,
    HTMLElement& element_to_replace,
    EditingState* editing_state = nullptr) {
  DCHECK(element_to_replace.isConnected()) << element_to_replace;
  Document& expected_document = element_to_replace.GetDocument();
  ContainerNode* parent_node = element_to_replace.parentNode();
  parent_node->InsertBefore(new_element, &element_to_replace);

  NodeVector children;
  GetChildNodes(element_to_replace, children);
  for (const auto& child : children) {
    if (child->parentNode() != &element_to_replace) {
      if (editing_state) {
        editing_state->Abort();
      }
      return;
    }
    new_element->AppendChild(child);
    if (!expected_document.IsActive() || !new_element->isConnected() ||
        new_element->GetDocument() != expected_document ||
        element_to_replace.parentNode() != parent_node) {
      if (editing_state) {
        editing_state->Abort();
      }
      return;
    }
  }

  new_element->RemoveAllAttributes();
  // Make a copy of element_to_replace's attributes since setting attributes
  // on new_element could run script and thus modify attributes on either
  // element.
  AttributeVector attributes(element_to_replace.Attributes());
  for (const Attribute& attr : attributes) {
    new_element->SetAttributeWithoutValidation(attr.GetName(), attr.Value());
  }

  if (element_to_replace.parentNode() == parent_node) {
    parent_node->RemoveChild(&element_to_replace, ASSERT_NO_EXCEPTION);
  }
  if (editing_state &&
      (!expected_document.IsActive() || !new_element->isConnected() ||
       new_element->GetDocument() != expected_document)) {
    editing_state->Abort();
  }
}

void ReplaceNodeWithSpanCommand::DoApply(EditingState* editing_state) {
  if (!GetDocument().IsActive() || !element_to_replace_->isConnected() ||
      element_to_replace_->GetDocument() != GetDocument()) {
    editing_state->Abort();
    return;
  }
  if (!span_element_) {
    span_element_ = MakeGarbageCollected<HTMLSpanElement>(
        element_to_replace_->GetDocument());
  }
  SwapInNodePreservingAttributesAndChildren(
      span_element_.Get(), *element_to_replace_, editing_state);
}

void ReplaceNodeWithSpanCommand::DoUnapply() {
  if (!span_element_->isConnected())
    return;
  SwapInNodePreservingAttributesAndChildren(element_to_replace_.Get(),
                                            *span_element_);
}

String ReplaceNodeWithSpanCommand::ToString() const {
  return "ReplaceNodeWithSpanCommand";
}

void ReplaceNodeWithSpanCommand::Trace(Visitor* visitor) const {
  visitor->Trace(element_to_replace_);
  visitor->Trace(span_element_);
  SimpleEditCommand::Trace(visitor);
}

}  // namespace blink
