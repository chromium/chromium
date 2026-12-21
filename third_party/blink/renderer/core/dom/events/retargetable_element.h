// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_DOM_EVENTS_RETARGETABLE_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_DOM_EVENTS_RETARGETABLE_ELEMENT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/forward.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class Element;
class Event;
class Node;
class ShadowRoot;

// Stores an Element along with its initial ancestor ShadowRoot chain so that
// retargeting cannot be bypassed if the element (or an intermediate shadow
// host) is later detached from its shadow tree.
//
// TODO(crbug.com/591885440): Narrow Node* to Element* once TouchEventManager
// stores Element* targets instead of Node*.
//
// TODO(https://crbug.com/597446074): Consider replacing local tracking with a
// closer integration of cached nodes with DOM changes.
class CORE_EXPORT RetargetableElement {
  DISALLOW_NEW();

 public:
  RetargetableElement();
  RetargetableElement(const RetargetableElement&);
  RetargetableElement& operator=(const RetargetableElement&);
  RetargetableElement(RetargetableElement&&) noexcept;
  RetargetableElement& operator=(RetargetableElement&&) noexcept;
  ~RetargetableElement();

  // Retains `node` (which may be nullptr) as a Member<Node> and snapshots its
  // ancestor ShadowRoots.
  void Set(Node* node);

  // Retains `node` (which may be nullptr) as a Member<Node> without
  // snapshotting ancestor ShadowRoots (and clears any previously recorded
  // ShadowRoots).
  void SetRaw(Node* node);

  // Returns the stored node retargeted against `event`'s current TreeScope
  // (or the document when `event` has no Node `currentTarget`), respecting
  // the snapshotted ancestor ShadowRoots.
  Node* Get(const Event& event) const;

  // Resolves the stored node against its snapshotted ancestor ShadowRoots
  // without a target TreeScope. Returns the outermost shadow host whose
  // recorded inner node has left its ShadowRoot, or the stored node itself
  // (which may be nullptr) if all recorded boundaries remain intact.
  Node* Resolve() const;

  // If `host` is a recorded ancestor shadow host in the snapshot, checks only
  // ShadowRoots strictly outer than `host` and returns the outermost violated
  // host, or `host` itself if all outer boundaries remain intact. Returns
  // nullptr if `host` is nullptr or not in the snapshot.
  Node* ResolveAncestorHost(Element* host) const;

  Node* Raw() const { return node_; }

  void Trace(Visitor* visitor) const;

 private:
  // Checks recorded ShadowRoots (ordered innermost to outermost) from
  // outermost down to `min_shadow_root_index` (inclusive), returning the
  // outermost host whose recorded inner node no longer belongs to that
  // ShadowRoot. Returns `fallback` (which may be nullptr) when no checked
  // boundary is violated or `min_shadow_root_index` is out of range.
  Node* ResolveFrom(Node* fallback, wtf_size_t min_shadow_root_index) const;

  Member<Node> node_;
  HeapVector<Member<const ShadowRoot>> shadow_roots_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_DOM_EVENTS_RETARGETABLE_ELEMENT_H_
