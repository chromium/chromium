// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"

#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/static_node_list.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

SandboxWorldNode::SandboxWorldNode(SandboxWorldContext* context, Node* node)
    : context_(context), node_(node) {
  DCHECK(context_);
  DCHECK(node_);
}

bool SandboxWorldNode::CheckWorldIsAlive(
    ExceptionState& exception_state) const {
  if (context_->IsAlive()) [[likely]] {
    return true;
  }
  exception_state.ThrowTypeError(SandboxWorldContext::kDestroyedWorldMessage);
  return false;
}

uint16_t SandboxWorldNode::nodeType(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return 0;
  }
  return node_->getNodeType();
}

String SandboxWorldNode::nodeName(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  return node_->nodeName();
}

String SandboxWorldNode::nodeValue(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  return node_->nodeValue();
}

String SandboxWorldNode::textContent(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  return node_->textContent();
}

SandboxWorldNode* SandboxWorldNode::parentNode(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->parentNode());
}

SandboxWorldNode* SandboxWorldNode::firstChild(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->firstChild());
}

SandboxWorldNode* SandboxWorldNode::lastChild(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->lastChild());
}

SandboxWorldNode* SandboxWorldNode::previousSibling(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->previousSibling());
}

SandboxWorldNode* SandboxWorldNode::nextSibling(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->nextSibling());
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::getChildNodes(
    ExceptionState& exception_state) const {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  for (Node* child = node_->firstChild(); child; child = child->nextSibling()) {
    result.push_back(context_->Wrap(child));
  }
  return result;
}

bool SandboxWorldNode::hasAttribute(const String& name,
                                    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  return element && element->hasAttribute(AtomicString(name));
}

String SandboxWorldNode::getAttribute(const String& name,
                                      ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* element = DynamicTo<Element>(node_.Get());
  return element ? element->getAttribute(AtomicString(name)) : String();
}

Vector<String> SandboxWorldNode::getAttributeNames(
    ExceptionState& exception_state) const {
  Vector<String> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  if (auto* element = DynamicTo<Element>(node_.Get())) {
    for (const AtomicString& name : element->getAttributeNames()) {
      result.push_back(name);
    }
  }
  return result;
}

SandboxWorldNode* SandboxWorldNode::querySelector(
    const String& selectors,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  if (!container) {
    return nullptr;
  }
  // A DOMException is a real binding. Record the failure in a dummy exception
  // state, then throw a plain TypeError.
  DummyExceptionStateForTesting selector_exception_state;
  Element* element = container->QuerySelector(AtomicString(selectors),
                                              selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return nullptr;
  }
  return context_->Wrap(element);
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::querySelectorAll(
    const String& selectors,
    ExceptionState& exception_state) const {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  if (!container) {
    return result;
  }
  DummyExceptionStateForTesting selector_exception_state;
  StaticElementList* elements = container->QuerySelectorAll(
      AtomicString(selectors), selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return result;
  }
  if (!elements) {
    return result;
  }
  for (unsigned i = 0; i < elements->length(); ++i) {
    result.push_back(context_->Wrap(elements->item(i)));
  }
  return result;
}

void SandboxWorldNode::Detach() {
  node_ = nullptr;
}

v8::Local<v8::Value> SandboxWorldNode::Wrap(ScriptState* script_state) {
  v8::Local<v8::Value> wrapper = ScriptWrappable::Wrap(script_state);
  // The wrapper has no own properties, so a frozen wrapper is the same as a
  // non-extensible wrapper. The V8 API has no call for the weaker level.
  CHECK(wrapper.As<v8::Object>()
            ->SetIntegrityLevel(script_state->GetContext(),
                                v8::IntegrityLevel::kFrozen)
            .FromMaybe(false));
  return wrapper;
}

void SandboxWorldNode::Trace(Visitor* visitor) const {
  visitor->Trace(context_);
  visitor->Trace(node_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
