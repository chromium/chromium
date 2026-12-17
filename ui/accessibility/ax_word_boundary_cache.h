// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ACCESSIBILITY_AX_WORD_BOUNDARY_CACHE_H_
#define UI_ACCESSIBILITY_AX_WORD_BOUNDARY_CACHE_H_

#include <stdint.h>

#include <vector>

#include "base/containers/heap_array.h"
#include "base/memory/raw_ptr.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/accessibility/ax_node_id_forward.h"

namespace ui {

class AXNode;
struct AXWordOffsets;

// Owned by the AXComputedNodeData of a single scope root. A word can span
// boxes, so the first query segments a run and stores the starts and ends
// relative to each box, in UTF-16 code units.
// For "hel" + "lo", "hel" gets only a start at 0 and "lo" only an end at 2.
class AXWordBoundaryCache {
 public:
  struct Scope {
    // The walk must stay inside this subtree. A null root means to use the
    // existing attribute path instead of this cache.
    raw_ptr<const AXNode> root;
    // If true, apply Blink's word rules to this box alone.
    bool local;
  };

  static Scope FindScope(const AXNode& box);

  explicit AXWordBoundaryCache(uint64_t generation);
  ~AXWordBoundaryCache();

  uint64_t generation() const { return generation_; }

  // Returns this box's offsets for a non-null scope. The reference survives
  // later queries until the scope is invalidated.
  const AXWordOffsets& Get(const AXNode& box, Scope scope);

 private:
  struct Entry {
    uint32_t run;
    uint32_t index;
  };

  const uint64_t generation_;

  // A box ID maps to its offsets at runs_[entry.run][entry.index]. Each run
  // owns its array so adding another run doesn't move existing offsets.
  std::vector<base::HeapArray<AXWordOffsets>> runs_;
  absl::flat_hash_map<AXNodeID, Entry> entries_;
};

}  // namespace ui

#endif  // UI_ACCESSIBILITY_AX_WORD_BOUNDARY_CACHE_H_
