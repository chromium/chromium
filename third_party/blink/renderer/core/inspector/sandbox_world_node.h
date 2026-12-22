// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_NODE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_NODE_H_

#include <optional>

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class AtomicString;
class ExceptionState;
class Node;
class SandboxWorldContext;
class ScriptState;

// A read-only view of a Node. This is a prototype, see SandboxWorldContext.
// A sandbox world gets SandboxWorldNode wrappers and never gets wrappers of
// the Node. All members return primitive values or other SandboxWorldNode
// objects. No member runs main world script or changes the DOM.
class SandboxWorldNode final : public ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  SandboxWorldNode(SandboxWorldContext*, Node*);

  uint16_t nodeType(ExceptionState&) const;
  String nodeName(ExceptionState&) const;
  String nodeValue(ExceptionState&) const;
  String textContent(ExceptionState&) const;
  String tagName(ExceptionState&) const;
  String id(ExceptionState&) const;
  String className(ExceptionState&) const;

  SandboxWorldNode* body(ExceptionState&);
  SandboxWorldNode* documentElement(ExceptionState&);
  SandboxWorldNode* head(ExceptionState&);
  SandboxWorldNode* scrollingElement(ExceptionState&);
  String URL(ExceptionState&) const;
  String title(ExceptionState&) const;
  String readyState(ExceptionState&) const;
  String referrer(ExceptionState&) const;
  String visibilityState(ExceptionState&) const;
  std::optional<bool> hidden(ExceptionState&) const;
  ScriptValue location(ScriptState*, ExceptionState&) const;
  SandboxWorldNode* activeElement(ExceptionState&);
  SandboxWorldNode* getElementById(const String& element_id, ExceptionState&);
  SandboxWorldNode* elementFromPoint(double x, double y, ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> elementsFromPoint(double x,
                                                         double y,
                                                         ExceptionState&);
  SandboxWorldNode* parentNode(ExceptionState&) const;
  SandboxWorldNode* firstChild(ExceptionState&) const;
  SandboxWorldNode* lastChild(ExceptionState&) const;
  SandboxWorldNode* previousSibling(ExceptionState&) const;
  SandboxWorldNode* nextSibling(ExceptionState&) const;
  SandboxWorldNode* shadowRoot(ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> children(ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> getChildNodes(ExceptionState&) const;

  String value(ExceptionState&) const;
  std::optional<bool> checked(ExceptionState&) const;

  bool hasAttribute(const String& name, ExceptionState&) const;
  String getAttribute(const String& name, ExceptionState&) const;
  Vector<String> getAttributeNames(ExceptionState&) const;
  ScriptValue dataset(ScriptState*, ExceptionState&) const;

  SandboxWorldNode* querySelector(const String& selectors,
                                  ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> querySelectorAll(const String& selectors,
                                                        ExceptionState&) const;
  SandboxWorldNode* closest(const String& selectors, ExceptionState&) const;
  bool matches(const String& selectors, ExceptionState&) const;
  ScriptValue getBoundingClientRect(ScriptState*, ExceptionState&) const;

  // Web IDL named property getter/query/enumerator backed by
  // SandboxWorldObjectMirror.
  ScriptValue AnonymousNamedGetter(ScriptState*,
                                   const AtomicString& name,
                                   ExceptionState&) const;
  bool NamedPropertyQuery(const AtomicString& name, ExceptionState&) const;
  void NamedPropertyEnumerator(Vector<String>& names, ExceptionState&) const;

  // Drops the reference to the node. SandboxWorldContext calls this function
  // when the world is destroyed. Each member throws after that point, see
  // CheckWorldIsAlive().
  void Detach();

  // Returns the underlying DOM node, or nullptr after Detach().
  Node* GetNode() { return node_; }

  bool BelongsTo(const SandboxWorldContext* context) const {
    return context_ == context;
  }

  void Trace(Visitor*) const override;

 private:
  // Returns false and throws a TypeError if the world is destroyed. Script of
  // a destroyed world can still run, for example in a promise reaction. Each
  // member must call this function first.
  bool CheckWorldIsAlive(ExceptionState&) const;

  Member<SandboxWorldContext> context_;
  Member<Node> node_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_NODE_H_
