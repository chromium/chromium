// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_NODE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_NODE_H_

#include <cstdint>
#include <optional>

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class AtomicString;
class CheckVisibilityOptions;
class ExceptionState;
class Node;
class SandboxWorldContext;
class ScriptState;

// A read-only view of a Node. This is a prototype, see SandboxWorldContext.
// A sandbox world gets SandboxWorldNode wrappers and never gets wrappers of
// the Node. All members return primitive values or other SandboxWorldNode
// objects. No member runs main world script or changes the DOM.
class CORE_EXPORT SandboxWorldNode final : public ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  SandboxWorldNode(SandboxWorldContext*, Node*);

  uint16_t nodeType(ExceptionState&) const;
  String nodeName(ExceptionState&) const;
  String nodeValue(ExceptionState&) const;
  String textContent(ExceptionState&) const;
  String innerText(ExceptionState&) const;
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
  SandboxWorldNode* parentElement(ExceptionState&);
  SandboxWorldNode* firstChild(ExceptionState&) const;
  SandboxWorldNode* lastChild(ExceptionState&) const;
  SandboxWorldNode* previousSibling(ExceptionState&) const;
  SandboxWorldNode* nextSibling(ExceptionState&) const;
  SandboxWorldNode* firstElementChild(ExceptionState&);
  SandboxWorldNode* lastElementChild(ExceptionState&);
  SandboxWorldNode* previousElementSibling(ExceptionState&);
  SandboxWorldNode* nextElementSibling(ExceptionState&);
  uint32_t childElementCount(ExceptionState&) const;
  bool isConnected(ExceptionState&) const;
  bool contains(const SandboxWorldNode* other, ExceptionState&) const;
  SandboxWorldNode* getRootNode(ExceptionState&);
  SandboxWorldNode* shadowRoot(ExceptionState&) const;
  SandboxWorldNode* host(ExceptionState&);
  SandboxWorldNode* assignedSlot(ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> assignedNodes(ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> assignedElements(ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> children(ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> getChildNodes(ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> getElementsByTagName(
      const String& qualified_name,
      ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> getElementsByClassName(
      const String& class_names,
      ExceptionState&);

  // Form control values (`value()` / `checked()` / `selected()` /
  // `selectedIndex()` / `selectedOptions()`), `value` attributes, text under
  // sensitive elements (`nodeValue()` / `textContent()` / `innerText()`), and
  // scroll geometry (`scrollWidth()` / `scrollHeight()` / `scrollTop()` /
  // `scrollLeft()`) are redacted when `Element::ShouldRedactSensitiveContent()`
  // is true; see //docs/security/sensitive-field-values.md.
  String value(ExceptionState&) const;
  std::optional<bool> checked(ExceptionState&) const;
  std::optional<bool> disabled(ExceptionState&) const;
  std::optional<bool> readOnly(ExceptionState&) const;
  std::optional<bool> required(ExceptionState&) const;
  std::optional<bool> multiple(ExceptionState&) const;
  std::optional<bool> selected(ExceptionState&) const;
  std::optional<int32_t> selectedIndex(ExceptionState&) const;
  HeapVector<Member<SandboxWorldNode>> options(ExceptionState&);
  HeapVector<Member<SandboxWorldNode>> selectedOptions(ExceptionState&);
  String placeholder(ExceptionState&) const;
  String type(ExceptionState&) const;
  String name(ExceptionState&) const;
  String href(ExceptionState&) const;
  String src(ExceptionState&) const;
  String alt(ExceptionState&) const;
  std::optional<int32_t> tabIndex(ExceptionState&) const;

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
  ScriptValue getClientRects(ScriptState*, ExceptionState&) const;
  std::optional<int32_t> scrollWidth(ExceptionState&) const;
  std::optional<int32_t> scrollHeight(ExceptionState&) const;
  std::optional<double> scrollTop(ExceptionState&) const;
  std::optional<double> scrollLeft(ExceptionState&) const;
  std::optional<int32_t> clientWidth(ExceptionState&) const;
  std::optional<int32_t> clientHeight(ExceptionState&) const;
  std::optional<int32_t> offsetWidth(ExceptionState&) const;
  std::optional<int32_t> offsetHeight(ExceptionState&) const;
  std::optional<int32_t> offsetTop(ExceptionState&) const;
  std::optional<int32_t> offsetLeft(ExceptionState&) const;
  bool checkVisibility(CheckVisibilityOptions* options, ExceptionState&) const;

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
