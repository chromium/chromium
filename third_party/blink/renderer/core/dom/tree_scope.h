/*
 * Copyright (C) 2011 Google Inc. All Rights Reserved.
 * Copyright (C) 2012 Apple Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_DOM_TREE_SCOPE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_DOM_TREE_SCOPE_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/tree_ordered_map.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry_assignment.h"
#include "third_party/blink/renderer/core/html/forms/radio_button_group_scope.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class Animation;
class CSSStyleSheet;
class ContainerNode;
class CustomElementRegistry;
class DomSelection;
class Document;
class Element;
class Focusable;
class HTMLMapElement;
class HitTestRequest;
class HitTestResult;
class IdTargetObserverRegistry;
class Node;
class PatchMarkerMap;
class ProcessingInstruction;
class SVGTreeScopeResources;
class ScopedStyleResolver;
class ScriptState;
class StyleSheetList;
class V8ObservableArrayCSSStyleSheet;

// The root node of a document tree (in which case this is a Document) or of a
// shadow tree (in which case this is a ShadowRoot). Various things, like
// element IDs, are scoped to the TreeScope in which they are rooted, if any.
//
// A class which inherits both Node and TreeScope must call clearRareData() in
// its destructor so that the Node destructor no longer does problematic
// NodeList cache manipulation in the destructor.
class CORE_EXPORT TreeScope : public GarbageCollectedMixin {
 public:
  enum HitTestPointType {
    kInternal = 1 << 1,
    kWebExposed = 1 << 2,
  };

  // DocumentOrShadowRoot web-exposed:
  Element* activeElement() const;
  Focusable* activeFocusable() const;
  StyleSheetList* styleSheets() { return &StyleSheets(); }
  V8ObservableArrayCSSStyleSheet* adoptedStyleSheets() {
    return &EnsureAdoptedStyleSheets();
  }
  DomSelection* getSelection() { return GetSelection(); }
  HeapVector<Member<Animation>> getAnimations();
  Element* elementFromPoint(double x, double y) {
    return ElementFromPoint(x, y);
  }
  HeapVector<Member<Element>> elementsFromPoint(double x, double y) {
    return ElementsFromPoint(x, y);
  }
  Element* pointerLockElement();
  Element* fullscreenElement();
  Element* pictureInPictureElement();

  TreeScope* ParentTreeScope() const { return parent_tree_scope_.Get(); }

  // is_pseudo_allowed:
  // - if true, PseudoElement can be returned
  // - if false, PseudoElement will be retargeted to some Element according to
  // the rules.
  Element* AdjustedFocusedElement(bool is_pseudo_allowed = true) const;
  // Finds a retargeted element to the given argument, when the retargeted
  // element is in this TreeScope. Returns null otherwise.
  // TODO(kochi): once this algorithm is named in the spec, rename the method
  // name.
  Element* AdjustedElement(const Element&) const;
  Element* getElementById(const AtomicString&) const;
  const HeapVector<Member<Element>>& GetAllElementsById(
      const AtomicString&) const;
  bool HasElementWithId(const AtomicString& id) const;
  bool ContainsMultipleElementsWithId(const AtomicString& id) const;
  void AddElementById(const AtomicString& element_id, Element&);
  void RemoveElementById(const AtomicString& element_id, Element&);

  void AddPatchMarker(ProcessingInstruction&);
  ProcessingInstruction* FindPatchMarker(const AtomicString& name,
                                         const ContainerNode& scope) const;

  Document& GetDocument() const {
    DCHECK(document_);
    return *document_;
  }

  Node* AncestorInThisScope(Node*) const;

  void AddImageMap(HTMLMapElement&);
  void RemoveImageMap(HTMLMapElement&,
                      const AtomicString& name,
                      const AtomicString& id);
  HTMLMapElement* GetImageMap(const String& url) const;

  Element* ElementFromPoint(double x, double y) const;
  Element* HitTestPoint(double x, double y, const HitTestRequest&) const;
  HeapVector<Member<Element>> ElementsFromPoint(double x, double y) const;
  HeapVector<Member<Element>> ElementsFromHitTestResult(HitTestResult&) const;

  DomSelection* GetSelection() const;

  Node& Retarget(const Node& target) const;
  Element& Retarget(const Element& target) const;

  Element* AdjustedFocusedElementInternal(const Element& target) const;

  // Find first anchor which matches the given URL fragment.
  // First searches for an element with the given ID, but if that fails, then
  // looks for an anchor with the given name. ID matching is always case
  // sensitive, but Anchor name matching is case sensitive in strict mode and
  // not case sensitive in quirks mode for historical compatibility reasons.
  // First searches for the raw fragment if not an SVG document, then searches
  // with the URL decoded fragment.
  Node* FindAnchor(const String& fragment);
  bool CanLookupUsingFindAnchor(const Element& el) const;
  bool AnchorNameMatches(const AtomicString& anchor_name,
                         const String& name) const;
  bool ElementMatchesAnchorName(const Element& el, const String& name) const;

  // Used by the basic DOM mutation methods (e.g., appendChild()).
  void AdoptIfNeeded(Node&);

  ContainerNode& RootNode() const { return *root_node_; }

  IdTargetObserverRegistry* GetIdTargetObserverRegistry() const {
    return id_target_observer_registry_ ? id_target_observer_registry_.Get()
                                        : nullptr;
  }
  IdTargetObserverRegistry& EnsureIdTargetObserverRegistry();

  RadioButtonGroupScope& GetRadioButtonGroupScope() {
    return radio_button_group_scope_;
  }

  bool IsInclusiveAncestorOf(const TreeScope&) const;
  uint16_t ComparePosition(const TreeScope&) const;

  const TreeScope* CommonAncestorTreeScope(const TreeScope& other) const;
  TreeScope* CommonAncestorTreeScope(TreeScope& other);

  Element* GetElementByAccessKey(const String& key) const;

  void Trace(Visitor*) const override;

  ScopedStyleResolver* GetScopedStyleResolver() const {
    return scoped_style_resolver_.Get();
  }
  ScopedStyleResolver& EnsureScopedStyleResolver();
  void ClearScopedStyleResolver();

  SVGTreeScopeResources* ExistingSVGTreeScopedResources() const {
    return svg_tree_scoped_resources_.Get();
  }
  SVGTreeScopeResources& EnsureSVGTreeScopedResources();

  StyleSheetList& StyleSheets();

  V8ObservableArrayCSSStyleSheet* AdoptedStyleSheets() const {
    return adopted_style_sheets_.Get();
  }
  V8ObservableArrayCSSStyleSheet& EnsureAdoptedStyleSheets();
  bool HasAdoptedStyleSheets() const;
  void ReplaceAdoptedStyleSheet(CSSStyleSheet& old_sheet,
                                CSSStyleSheet& new_sheet);
  void AppendAdoptedStyleSheets(HeapVector<Member<CSSStyleSheet>>&&);
  void SetAdoptedStyleSheetsForTesting(HeapVector<Member<CSSStyleSheet>>);
  void ClearAdoptedStyleSheets();


  // Returns the custom element registry associated with this tree scope.
  //
  // DOMWrapperWorld rule: any caller that will hand the returned registry
  // to script must pass the caller's ScriptState. Without it, an isolated
  // world (e.g., an extension content script) can reach a registry created
  // in a different world (typically the main world) and leak raw cross-
  // world v8 objects -- e.g., custom-element constructors handed out via
  // the shared `when_defined_promise_map_`. When ScriptState is supplied,
  // this method returns nullptr if the registry's creation world differs
  // from the caller's world (or, for the global registry, if the caller is
  // not in the main world).
  //
  // Callers that only use the registry for blink-internal work (creating
  // elements, managing element<->registry associations, serialization,
  // etc.) may omit `script_state` (or pass nullptr) to bypass the world
  // check.
  CustomElementRegistry* customElementRegistry(
      ScriptState* script_state = nullptr) const;
  // Sets how this tree scope resolves its custom element registry
  // Return true when it was set successfully, return false otherwise.
  bool SetCustomElementRegistry(CustomElementRegistryAssignment);

  bool IsWaitingForScopedRegistry() const;

  // Given a `node` targeteted by an event, returns the element that this event
  // should be dispatched to.
  Element* ElementForHitTest(Node*, HitTestPointType) const;

 protected:
  TreeScope(ContainerNode&, Document&);
  explicit TreeScope(Document&);
  virtual ~TreeScope();

  void SetDocument(Document& document);
  void SetParentTreeScope(TreeScope&);

 private:
  static void OnAdoptedStyleSheetSet(GarbageCollectedMixin*,
                                     ScriptState*,
                                     V8ObservableArrayCSSStyleSheet&,
                                     uint32_t,
                                     Member<CSSStyleSheet>&);
  static void OnAdoptedStyleSheetDelete(GarbageCollectedMixin*,
                                        ScriptState*,
                                        V8ObservableArrayCSSStyleSheet&,
                                        uint32_t);

  Element* FindAnchorWithName(const String& name);

  void StyleSheetWasAdded(CSSStyleSheet* sheet);
  void StyleSheetWasRemoved(CSSStyleSheet* sheet);

  subtle::UncompressedMember<Document> document_;
  Member<ContainerNode> root_node_;
  Member<TreeScope> parent_tree_scope_;

  Member<TreeOrderedMap> elements_by_id_;
  Member<TreeOrderedMap> image_maps_by_name_;
  Member<PatchMarkerMap> patch_markers_by_name_;

  Member<IdTargetObserverRegistry> id_target_observer_registry_;

  Member<ScopedStyleResolver> scoped_style_resolver_;

  mutable Member<DomSelection> selection_;

  RadioButtonGroupScope radio_button_group_scope_;

  Member<SVGTreeScopeResources> svg_tree_scoped_resources_;

  Member<StyleSheetList> style_sheet_list_;

  Member<V8ObservableArrayCSSStyleSheet> adopted_style_sheets_;

  // `CustomElementRegistryAssignment` is stack-allocated for transient
  // assignment operations. TreeScope stores the equivalent persistent state as
  // a traced registry pointer plus a waiting flag.
  Member<CustomElementRegistry> custom_element_registry_;
  // By default, TreeScope attempts to retrieve the global custom element
  // registry before it has been explicitly set. In cases where TreeScope is
  // waiting for registry initialization, we use this flag to indicate that the
  // registry is currently NULL. This ensures that nullptr is returned instead
  // of falling back to the default global registry behavior.
  bool waiting_for_registry_ = false;
};

inline bool TreeScope::HasElementWithId(const AtomicString& id) const {
  DCHECK(!id.IsNull());
  return elements_by_id_ && elements_by_id_->Contains(id);
}

inline bool TreeScope::ContainsMultipleElementsWithId(
    const AtomicString& id) const {
  return elements_by_id_ && elements_by_id_->ContainsMultiple(id);
}

DEFINE_COMPARISON_OPERATORS_WITH_REFERENCES(TreeScope)

HitTestResult HitTestInDocument(Document*, double x, double y);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_DOM_TREE_SCOPE_H_
