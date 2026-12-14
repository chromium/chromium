// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_tree_update_util.h"

#include <utility>

#include "base/metrics/histogram_macros.h"
#include "ui/accessibility/ax_tree_update.h"

namespace ui {

// Two tree updates can be merged into one if the second one
// doesn't clear a subtree, doesn't have new tree data, and
// doesn't have a new root id - in other words the second tree
// update consists of only changes to nodes.
bool AXTreeUpdatesCanBeMerged(const AXTreeUpdate& u1, const AXTreeUpdate& u2) {
  if (u1.node_id_to_clear != kInvalidAXNodeID ||
      u2.node_id_to_clear != kInvalidAXNodeID) {
    return false;
  }

  if (u2.has_tree_data && u2.tree_data != u1.tree_data) {
    return false;
  }

  if (u2.root_id != u1.root_id) {
    return false;
  }

  if (u1.event_from != u2.event_from) {
    return false;
  }

  if (u1.event_from_action != u2.event_from_action) {
    return false;
  }

  if (u1.event_intents != u2.event_intents) {
    return false;
  }

  return true;
}

bool MergeAXTreeUpdates(std::vector<AXTreeUpdate>& src,
                        std::vector<AXTreeUpdate>* dst) {
  SCOPED_UMA_HISTOGRAM_TIMER_MICROS(
      "Accessibility.Performance.MergeAXTreeUpdates");

  size_t merge_count = 0;
  size_t last_merge_target = 0;
  for (size_t i = 1; i < src.size(); i++) {
    if (AXTreeUpdatesCanBeMerged(src[last_merge_target], src[i])) {
      merge_count++;
    } else {
      last_merge_target = i;
    }
  }

  // Doing a single merge isn't necessarily worth it because
  // copying the tree updates takes time too so the total
  // savings is less. But two more more merges is probably
  // worth the overhead of copying.
  if (merge_count < 2)
    return false;

  dst->resize(src.size() - merge_count);
  size_t dst_index = 0;
  size_t i = 0;
  while (i < src.size()) {
    // Compute the end of the consecutive run mergeable into `src[i]` so the
    // final node vector capacity can be reserved once before moving.
    size_t run_end = i + 1;
    size_t total_nodes = src[i].nodes.size();
    while (run_end < src.size() &&
           AXTreeUpdatesCanBeMerged(src[i], src[run_end])) {
      total_nodes += src[run_end].nodes.size();
      ++run_end;
    }

    (*dst)[dst_index] = std::move(src[i]);
    if (run_end > i + 1) {
      std::vector<AXNodeData>& dst_nodes = (*dst)[dst_index].nodes;
      dst_nodes.reserve(total_nodes);
      for (size_t j = i + 1; j < run_end; ++j) {
        for (auto& src_node : src[j].nodes) {
          dst_nodes.push_back(std::move(src_node));
        }
      }
    }
    ++dst_index;
    i = run_end;
  }

  return true;
}

}  // namespace ui
