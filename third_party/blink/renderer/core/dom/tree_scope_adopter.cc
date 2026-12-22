/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2010, 2011 Apple Inc. All
 * rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved.
 * (http://www.torchmobile.com/)
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 */
#include "third_party/blink/renderer/core/dom/tree_scope_adopter.h"

#include "base/feature_list.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/attr.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/node_lists_node_data.h"
#include "third_party/blink/renderer/core/dom/node_rare_data.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/html/custom/custom_element.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry_assignment.h"

namespace blink {

void TreeScopeAdopter::Execute() const {
  WillMoveTreeToNewDocument(*to_adopt_);
  MoveTreeToNewScope(*to_adopt_);
  Document& old_document = OldScope().GetDocument();
  if (old_document == NewScope().GetDocument())
    return;
  old_document.DidMoveTreeToNewDocument(*to_adopt_);
}

void TreeScopeAdopter::MoveTreeToNewScope(Node& root) const {
  DCHECK(NeedsScopeChange());

  // If an element is moved from a document and then eventually back again the
  // collection cache for that element may contain stale data as changes made to
  // it will have updated the DOMTreeVersion of the document it was moved to. By
  // increasing the DOMTreeVersion of the donating document here we ensure that
  // the collection cache will be invalidated as needed when the element is
  // moved back.
  Document& old_document = OldScope().GetDocument();
  Document& new_document = NewScope().GetDocument();
  bool will_move_to_new_document = old_document != new_document;
  bool is_document_unmodified_and_uninteracted =
      IsDocumentEligibleForFastAdoption(old_document);

  // Pre-check for scoped custom element registry handling during tree scope
  // changes (both cross-document adoption and within-document scope changes).
  bool handle_registry =
      (old_document.ScopedCustomElementRegistryUsed() ||
       new_document.ScopedCustomElementRegistryUsed());
  if (handle_registry && will_move_to_new_document &&
      old_document.ScopedCustomElementRegistryUsed()) {
    new_document.SetScopedCustomElementRegistryUsed();
  }

  for (Node& node : NodeTraversal::InclusiveDescendantsOf(root)) {
    // Capture the element's registry BEFORE tree scope change. This is
    // necessary because UpdateTreeScope() below changes the element's tree
    // scope, and customElementRegistry() would then resolve through the new
    // tree scope instead of the original one. For example:
    // - An element from a template document (no browsing context, null registry)
    //   moved into a scoped shadow root would resolve to the scoped registry.
    // - A freshly created element (global registry) appended within-document
    //   into a scoped shadow root would inherit the scoped registry.
    CustomElementRegistry* pre_move_registry = nullptr;
    bool need_registry_assignment = false;
    if (handle_registry) {
      if (Element* element = DynamicTo<Element>(node)) {
        pre_move_registry = element->customElementRegistry();
        need_registry_assignment = true;
      }
    }

    UpdateTreeScope(node);

    if (will_move_to_new_document) {
      MoveNodeToNewDocument(node, old_document,
                            is_document_unmodified_and_uninteracted);
    } else if (NodeRareData* rare_data = node.RareData()) {
      if (rare_data->NodeLists())
        rare_data->NodeLists()->AdoptTreeScope();
    }

    // 3. if inclusiveDescendant is an element
    auto* element = DynamicTo<Element>(node);
    if (!element)
      continue;

    // 3-1. Set the node document of each attribute in inclusiveDescendant's
    // attribute list to document.
    if (HeapVector<Member<Attr>>* attrs = element->GetAttrNodeList()) {
      for (const auto& attr : *attrs)
        MoveTreeToNewScope(*attr);
    }

    // Pseudo-elements can be preserved across state-preserving atomic moves
    // (moveBefore()), so update their TreeScope alongside their originating
    // element.
    if (NodeRareData* rare_data = element->RareData()) {
      for (PseudoElement* pseudo_element : rare_data->GetPseudoElements()) {
        MoveTreeToNewScope(*pseudo_element);
      }
    }

    // 3-2. If inclusiveDescendant's custom element registry is a global custom
    // element registry then set inclusiveDescendant's custom element registry
    // to document's effective global custom element registry.
    if (need_registry_assignment) {
      if (will_move_to_new_document) {
        // Cross-document: elements with null registry (e.g., from a template
        // document with no browsing context) or global registry should get the
        // new document's effective global registry.
        if (!pre_move_registry || pre_move_registry->IsGlobalRegistry()) {
          CustomElementRegistry* effective_global =
              new_document.EffectiveGlobalCustomElementRegistry();
          element->SetCustomElementRegistry(
              CustomElementRegistryAssignment::ResolveNullableRegistry(
                  effective_global,
                  CustomElementRegistryAssignment::NullRegistryFallback::kWait),
              /*always_retain_registry=*/true);
        }
      } else {
        // Within-document scope change (e.g., document scope -> shadow root
        // scope). If the element doesn't have an explicitly set registry, it
        // was implicitly using the old scope's registry. Since UpdateTreeScope()
        // already changed the tree scope, the implicit fallback now returns the
        // new scope's registry. Explicitly save the old scope's registry to
        // preserve the element's original registry association.
        NodeRareData* rare_data = element->RareData();
        if (!rare_data || !rare_data->HasCustomElementRegistrySet()) {
          auto* new_registry = NewScope().customElementRegistry();
          if (pre_move_registry != new_registry) {
            element->SetCustomElementRegistry(
                CustomElementRegistryAssignment::ResolveNullableRegistry(
                    pre_move_registry,
                    CustomElementRegistryAssignment::NullRegistryFallback::
                        kWait),
                /*always_retain_registry=*/true);
          }
        }
      }
    }

    if (ShadowRoot* shadow = element->GetShadowRoot()) {
      shadow->SetParentTreeScope(NewScope());
      if (will_move_to_new_document) {
        MoveShadowTreeToNewDocument(*shadow, old_document, new_document,
                                    is_document_unmodified_and_uninteracted);
      }
    }
  }
}

void TreeScopeAdopter::MoveShadowTreeToNewDocument(
    ShadowRoot& shadow_root,
    Document& old_document,
    Document& new_document,
    bool is_document_unmodified_and_uninteracted) const {
  DCHECK_NE(old_document, new_document);
  old_document.GetStyleEngine().ShadowRootRemovedFromDocument(&shadow_root);
  if (old_document.TemplateDocumentHost() != &new_document &&
      new_document.TemplateDocumentHost() != &old_document) {
    // If this is not a move from a document to a <template> within it or vice
    // versa, we need to clear |shadow_root|'s adoptedStyleSheets.
    shadow_root.ClearAdoptedStyleSheets();
  }

  new_document.SetContainsShadowRoot();

  shadow_root.SetDocument(new_document);

  // Disconnected shadow roots with dirty slot assignment are tracked by their
  // document's SlotAssignmentEngine, for the recalc list. The old
  // document's entry is weak and filtered out when stale.
  if (!shadow_root.isConnected() && shadow_root.NeedsSlotAssignmentRecalc()) {
    new_document.GetSlotAssignmentEngine().AddShadowRootNeedingRecalc(
        shadow_root);
  }

  // 2. If inclusiveDescendant is a shadow root and inclusiveDescendant's custom
  // element registry is a global custom element registry, then set
  // inclusiveDescendant's custom element registry to document's effective
  // global custom element registry.
  auto* shadow_root_registry = shadow_root.customElementRegistry();
  if (old_document.ScopedCustomElementRegistryUsed() ||
      new_document.ScopedCustomElementRegistryUsed()) {
    if ((!shadow_root_registry &&
         !shadow_root.ShouldKeepCustomElementRegistryNull()) ||
        (shadow_root_registry && shadow_root_registry->IsGlobalRegistry())) {
      shadow_root_registry =
          new_document.EffectiveGlobalCustomElementRegistry();
      shadow_root.SetCustomElementRegistry(
          CustomElementRegistryAssignment::ResolveNullableRegistry(
              shadow_root_registry,
              CustomElementRegistryAssignment::NullRegistryFallback::kWait));
    }
  }

  if (shadow_root_registry) {
    shadow_root_registry->AssociatedWith(new_document);
  }

  MoveTreeToNewDocument(shadow_root, old_document, new_document,
                        is_document_unmodified_and_uninteracted);
}

void TreeScopeAdopter::MoveTreeToNewDocument(
    Node& root,
    Document& old_document,
    Document& new_document,
    bool is_document_unmodified_and_uninteracted) const {
  DCHECK_NE(old_document, new_document);
  for (Node& node : NodeTraversal::InclusiveDescendantsOf(root)) {
    MoveNodeToNewDocument(node, old_document,
                          is_document_unmodified_and_uninteracted);

    auto* element = DynamicTo<Element>(node);
    if (!element)
      continue;

    if (HeapVector<Member<Attr>>* attrs = element->GetAttrNodeList()) {
      for (const auto& attr : *attrs) {
        MoveTreeToNewDocument(*attr, old_document, new_document,
                              is_document_unmodified_and_uninteracted);
      }
    }

    if (ShadowRoot* shadow_root = element->GetShadowRoot()) {
      MoveShadowTreeToNewDocument(*shadow_root, old_document, new_document,
                                  is_document_unmodified_and_uninteracted);
    }
  }
}

void TreeScopeAdopter::WillMoveTreeToNewDocument(Node& root) const {
  Document& old_document = OldScope().GetDocument();
  Document& new_document = NewScope().GetDocument();
  if (old_document == new_document)
    return;

  for (Node& node : NodeTraversal::InclusiveDescendantsOf(root)) {
    DCHECK_EQ(old_document, node.GetDocument());
    node.WillMoveToNewDocument(new_document);

    if (auto* element = DynamicTo<Element>(node)) {
      // An element's custom element registry could be implied by its tree
      // scope's registry if the element's registry wasn't explicitly set
      // before. However, in the scenario of cross-document adoption, we need
      // to make sure the element keeps its knowledge about the prior registry
      // when it's moved to the new scope. Therefore, we're explicitly setting
      // the element's registry here to ensure the knowledge is kept even with
      // the scope change.
      if (old_document.ScopedCustomElementRegistryUsed()) {
        auto* registry = element->customElementRegistry();
        if (registry && registry == old_document.customElementRegistry()) {
          element->SetCustomElementRegistry(
              CustomElementRegistryAssignment::Explicit(registry),
              /*always_retain_registry=*/true);
        }
      }
      if (ShadowRoot* shadow_root = element->GetShadowRoot())
        WillMoveTreeToNewDocument(*shadow_root);

      if (HeapVector<Member<Attr>>* attrs = element->GetAttrNodeList()) {
        for (const auto& attr : *attrs)
          WillMoveTreeToNewDocument(*attr);
      }
    }
  }
}

#if DCHECK_IS_ON()
static bool g_did_move_to_new_document_was_called = false;
static Document* g_old_document_did_move_to_new_document_was_called_with =
    nullptr;

void TreeScopeAdopter::EnsureDidMoveToNewDocumentWasCalled(
    Document& old_document) {
  DCHECK(!g_did_move_to_new_document_was_called);
  DCHECK_EQ(old_document,
            g_old_document_did_move_to_new_document_was_called_with);
  g_did_move_to_new_document_was_called = true;
}
#endif

inline void TreeScopeAdopter::UpdateTreeScope(Node& node) const {
  DCHECK(!node.IsTreeScope());
  DCHECK(node.GetTreeScope() == OldScope());
  node.SetTreeScope(new_scope_);
  node.SetFlag(new_scope_->RootNode().IsShadowRoot(),
               Node::kIsInShadowTreeFlag);
}

inline void TreeScopeAdopter::MoveNodeToNewDocument(
    Node& node,
    Document& old_document,
    bool is_document_unmodified_and_uninteracted) const {
  Document& new_document = node.GetDocument();
  DCHECK_NE(old_document, new_document);
  DCHECK_EQ(old_document, OldScope().GetDocument());
  DCHECK_EQ(new_document, NewScope().GetDocument());

  if (!is_document_unmodified_and_uninteracted) {
    // fast adoption can skip all the checks below
    if (NodeRareData* rare_data = node.RareData()) {
      if (rare_data->NodeLists()) {
        rare_data->NodeLists()->AdoptDocument(old_document, new_document);
      }
      if (old_document.MayHaveMutationObservers()) {
        node.MoveMutationObserversToNewDocument(new_document);
      }
    }

    if (old_document.HasNodeIterators()) {
      old_document.MoveNodeIteratorsToNewDocument(node, new_document);
    }

    if (auto* element = DynamicTo<Element>(node)) {
      if (old_document.HasCachedAttrAssociatedElements()) {
        old_document.MoveElementCachedAttrAssociatedElementsMapToNewDocument(
            element, new_document);
      }
    }

    if (old_document.HasAnyNodeWithEventListeners()) {
      node.MoveEventListenersToNewDocument(old_document, new_document);
    }
  } else {
    // DCHECK all the fast adoption conditions
    DCHECK(!old_document.HasNodeIterators());
    DCHECK(!old_document.HasRanges());
    DCHECK(!old_document.HasAnyNodeWithEventListeners());
    DCHECK(!old_document.MayHaveMutationObservers());
    DCHECK(!old_document.ShouldInvalidateNodeListCaches());
    DCHECK(!old_document.HasCachedAttrAssociatedElements());
  }

  if (node.GetCustomElementState() == CustomElementState::kCustom) {
    CustomElement::EnqueueAdoptedCallback(To<Element>(node), old_document,
                                          new_document);
  }

#if DCHECK_IS_ON()
  g_did_move_to_new_document_was_called = false;
  g_old_document_did_move_to_new_document_was_called_with = &old_document;
#endif

  node.DidMoveToNewDocument(old_document);
#if DCHECK_IS_ON()
  DCHECK(g_did_move_to_new_document_was_called);
#endif
}

inline bool TreeScopeAdopter::IsDocumentEligibleForFastAdoption(
    Document& old_document) const {
  return !old_document.HasNodeIterators() && !old_document.HasRanges() &&
         !old_document.HasAnyNodeWithEventListeners() &&
         !old_document.MayHaveMutationObservers() &&
         !old_document.ShouldInvalidateNodeListCaches() &&
         !old_document.HasCachedAttrAssociatedElements();
}

}  // namespace blink
