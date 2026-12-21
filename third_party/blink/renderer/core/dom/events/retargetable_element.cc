// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/events/retargetable_element.h"

#include <ranges>
#include <utility>

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

RetargetableElement::RetargetableElement() = default;

RetargetableElement::RetargetableElement(const RetargetableElement&) = default;

RetargetableElement& RetargetableElement::operator=(
    const RetargetableElement&) = default;

RetargetableElement::RetargetableElement(RetargetableElement&& other) noexcept
    : node_(other.node_), shadow_roots_(std::move(other.shadow_roots_)) {
  other.node_ = nullptr;
}

RetargetableElement& RetargetableElement::operator=(
    RetargetableElement&& other) noexcept {
  if (this != &other) {
    node_ = other.node_;
    other.node_ = nullptr;
    shadow_roots_ = std::move(other.shadow_roots_);
  }
  return *this;
}

RetargetableElement::~RetargetableElement() = default;

void RetargetableElement::Set(Node* node) {
  SetRaw(node);
  if (!node) {
    return;
  }
  for (const ShadowRoot* root = node->ContainingShadowRoot(); root;
       root = root->host().ContainingShadowRoot()) {
    shadow_roots_.push_back(root);
  }
}

void RetargetableElement::SetRaw(Node* node) {
  node_ = node;
  shadow_roots_.clear();
}

Node* RetargetableElement::Get(const Event& event) const {
  if (!node_) {
    return nullptr;
  }
  const TreeScope* context_scope = nullptr;
  if (EventTarget* current_target = event.currentTarget()) {
    if (auto* current_target_node = current_target->ToNode()) {
      context_scope = &current_target_node->GetTreeScope();
    }
  }

  Node* result = node_;
  // `shadow_roots_` is stored innermost to outermost. Walk outermost to
  // innermost to find the outermost recorded ShadowRoot that does not enclose
  // `context_scope`, and stop at the first such boundary to clamp `result` to
  // that ShadowRoot's host so detached inner shadow nodes can never leak to
  // outer scopes.
  for (const ShadowRoot* shadow_root : std::views::reverse(shadow_roots_)) {
    bool is_in_scope = false;
    for (const TreeScope* scope = context_scope; scope;
         scope = scope->ParentTreeScope()) {
      if (scope == shadow_root) {
        is_in_scope = true;
        break;
      }
    }
    if (!is_in_scope) {
      result = &shadow_root->host();
      break;
    }
  }
  if (!context_scope ||
      &context_scope->GetDocument() != &result->GetDocument()) {
    return &result->GetDocument().Retarget(*result);
  }
  return &context_scope->Retarget(*result);
}

Node* RetargetableElement::Resolve() const {
  return ResolveFrom(node_, 0);
}

Node* RetargetableElement::ResolveAncestorHost(Element* host) const {
  if (!host) {
    return nullptr;
  }
  for (wtf_size_t i = 0; i < shadow_roots_.size(); ++i) {
    if (&shadow_roots_[i]->host() == host) {
      return ResolveFrom(host, i + 1);
    }
  }
  return nullptr;
}

Node* RetargetableElement::ResolveFrom(
    Node* fallback,
    wtf_size_t min_shadow_root_index) const {
  if (!fallback || shadow_roots_.size() <= min_shadow_root_index) {
    return fallback;
  }
  // Walk from outermost recorded ShadowRoot inward down to
  // `min_shadow_root_index`. If any node left its recorded ShadowRoot (e.g.
  // removed from a closed or UA shadow root and re-scoped to Document), fall
  // back to that ShadowRoot's host so inner shadow nodes are never exposed to
  // outer scopes.
  for (wtf_size_t i = shadow_roots_.size(); i > min_shadow_root_index; --i) {
    const ShadowRoot* shadow_root = shadow_roots_[i - 1];
    const Node* inner = (i == 1) ? node_.Get() : &shadow_roots_[i - 2]->host();
    if (inner->ContainingShadowRoot() != shadow_root) {
      return &shadow_root->host();
    }
  }
  return fallback;
}

void RetargetableElement::Trace(Visitor* visitor) const {
  visitor->Trace(node_);
  visitor->Trace(shadow_roots_);
}

}  // namespace blink
