// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CONTAINER_QUERY_LIST_CONTROLLER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CONTAINER_QUERY_LIST_CONTROLLER_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_linked_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/supplementable.h"

namespace blink {

class ContainerQueryList;
class Document;
class Element;

class CORE_EXPORT ContainerQueryListController final
    : public GarbageCollected<ContainerQueryListController>,
      public Supplement<Document> {
 public:
  static const char kSupplementName[];
  static ContainerQueryListController* From(Document&);
  static ContainerQueryListController* FromIfExists(Document&);

  explicit ContainerQueryListController(Document&);

  void AddContainerQueryList(Element&, ContainerQueryList&);

  bool NotifyChanges();
  bool HasPendingChanges() const;

  uint64_t SelectorCacheGeneration() const {
    return selector_cache_generation_;
  }
  static void InvalidateSelectorCache(Document&);
  static void InvalidateSelectorCacheFor(Element&);
  static void DidMoveToNewDocument(Element&, Document& old_document);

  void Trace(Visitor*) const override;

 private:
  using ListSet = GCedHeapLinkedHashSet<WeakMember<ContainerQueryList>>;

  HeapLinkedHashSet<WeakMember<Element>> elements_;
  HeapHashMap<WeakMember<Element>, Member<ListSet>> lists_by_element_;
  uint64_t selector_cache_generation_ = 1;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_CSS_CONTAINER_QUERY_LIST_CONTROLLER_H_
