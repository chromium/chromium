// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_word_boundary_cache.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/adapters.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/accessibility/ax_computed_node_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_text_utils.h"

namespace ui {
namespace {

using Role = ax::mojom::Role;
using Lists = ax::mojom::IntListAttribute;
using StringAttr = ax::mojom::StringAttribute;
using Direction = ax::mojom::WritingDirection;
using Boxes = std::vector<raw_ptr<const AXNode>>;

bool HasRawWords(const AXNode& box) {
  // Even an empty raw list is deliberate. Don't join through its box.
  return box.data().HasIntListAttribute(Lists::kWordStarts) ||
         box.data().HasIntListAttribute(Lists::kWordEnds);
}

bool IsEditable(const AXNode& node) {
  return node.HasState(ax::mojom::State::kEditable);
}

bool IsEmbeddingBoundary(const AXNode& node) {
  return IsEmbeddingElement(node.GetRole()) || node.GetRole() == Role::kPdfRoot;
}

bool IsNonTextWordBoundary(const AXNode& node) {
  const Role role = node.GetRole();

  // A word can't cross a paragraph or an accessibility tree boundary.
  if (node.GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject) ||
      IsRootLike(role) || node.data().HasChildTreeID()) {
    return true;
  }

  // Keep control and editor contents separate from surrounding text. Check
  // both field types directly because IsTextField() excludes ignored roots.
  if (IsControl(role) || node.data().IsAtomicTextField() ||
      node.data().IsNonAtomicTextField()) {
    return true;
  }

  // Graphics and media interrupt the text even when they expose children.
  if (IsImageOrVideo(role) || role == Role::kGraphicsObject ||
      role == Role::kAudio) {
    return true;
  }

  // An exposed leaf interrupts the run, but an empty ignored wrapper needn't.
  if (!node.IsIgnored() && node.IsLeaf()) {
    return true;
  }

  // Reduced AX modes can omit display. Don't assume a block in that case.
  const auto& display = node.GetStringAttribute(StringAttr::kDisplay);
  return !display.empty() && display != "inline" && display != "contents";
}

// A boundary can enclose a run (e.g. a text field), but a run approaching it
// from outside must stop rather than walk through it.
bool IsBoundary(const AXNode& node) {
  if (node.IsLineBreak() || node.GetRole() == Role::kListMarker ||
      node.GetRole() == Role::kRuby ||
      node.GetRole() == Role::kRubyAnnotation || IsEmbeddingBoundary(node)) {
    return true;
  }
  return !node.IsText() && IsNonTextWordBoundary(node);
}

std::optional<std::string_view> InheritedBoxText(const AXNode& box) {
  // Blink can omit a redundant name on an only child. With multiple boxes
  // we can't tell which part of the parent's text belongs to this one.
  const AXNode* parent = box.GetParent();
  if (!parent || parent->GetRole() != Role::kStaticText ||
      parent->GetChildCount() != 1) {
    return std::nullopt;
  }

  // Check both name sources without computing and caching a name on each box.
  if (!box.CanComputeStringAttribute(StringAttr::kName)) {
    return std::nullopt;
  }
  return parent->data().GetStringAttribute(StringAttr::kName);
}

// An empty view is known empty text; nullopt means the text is unknown.
std::optional<std::string_view> BoxText(const AXNode& box) {
  if (box.data().HasStringAttribute(StringAttr::kName)) {
    return box.data().GetStringAttribute(StringAttr::kName);
  }
  if (box.GetNameFrom() == ax::mojom::NameFrom::kAttributeExplicitlyEmpty) {
    return std::string_view();
  }
  return InheritedBoxText(box);
}

bool CanJoin(const AXNode& node, bool run_is_editable) {
  // Don't skip a hard break, hidden box or unexpected child of StaticText
  // to join the text on either side.
  if (node.GetRole() != Role::kInlineTextBox || node.IsLineBreak() ||
      node.IsIgnored()) {
    return false;
  }

  // A word must stay on one side of an editing boundary.
  if (IsEditable(node) != run_is_editable) {
    return false;
  }

  // Joining could change source-provided offsets. Projecting offsets back
  // onto the boxes also requires knowing each box's text length.
  return !HasRawWords(node) && BoxText(node).has_value();
}

// A segment is confined to one StaticText. It can join a neighboring segment
// only on a side where it reaches the edge of its own parent.
struct Segment {
  Boxes boxes;
  bool reaches_start = false;
  bool reaches_end = false;
  bool ordered = true;
  Direction direction = Direction::kNone;
};

// A single StaticText can contain every hard line of a textarea. Inspect
// only the segment reachable from the pivot, not the entire child vector.
Segment ReadSegment(const AXNode& text, size_t pivot, bool editable) {
  Segment result;
  const auto& children = text.GetAllChildren();
  if (pivot >= children.size() || !CanJoin(*children[pivot], editable)) {
    return result;
  }
  size_t first = pivot;
  size_t last = pivot + 1;
  while (first && CanJoin(*children[first - 1], editable)) {
    --first;
  }
  while (last < children.size() && CanJoin(*children[last], editable)) {
    ++last;
  }
  result.reaches_start = !first;
  result.reaches_end = last == children.size();
  for (size_t i = first; i < last; ++i) {
    const AXNode* box = children[i];
    result.boxes.push_back(box);
    auto dir = static_cast<Direction>(
        box->GetIntAttribute(ax::mojom::IntAttribute::kTextDirection));
    if (dir != Direction::kNone) {
      if (result.direction != Direction::kNone && result.direction != dir) {
        result.ordered = false;
      }
      result.direction = dir;
    }
  }
  // In reverse-flow text, box order may be visual rather than logical. We can
  // compare with the parent's full text only if we have all of its boxes.
  if (result.boxes.size() > 1 && (result.direction == Direction::kRtl ||
                                  result.direction == Direction::kBtt)) {
    result.ordered &= result.reaches_start && result.reaches_end;
    if (result.ordered) {
      std::string joined;
      for (const AXNode* box : result.boxes) {
        joined.append(*BoxText(*box));
      }
      result.ordered =
          joined == text.data().GetStringAttribute(StringAttr::kName);
    }
  }
  return result;
}

// Skip `from` and its descendants. If it has no sibling on the requested side,
// try its parent's sibling, but never a sibling of the walk root.
const AXNode* AdjacentSubtree(const AXNode& from,
                              const AXNode& root,
                              bool forward) {
  for (const AXNode* node = &from; node != &root; node = node->GetParent()) {
    if (const AXNode* sibling =
            forward ? node->GetNextSibling() : node->GetPreviousSibling()) {
      return sibling;
    }
  }
  return nullptr;
}

// Follow first children when searching forward, last children when searching
// backward. Inspect each wrapper so we don't skip a control or hard break.
const AXNode* AdjacentText(const AXNode& from,
                           const AXNode& root,
                           bool forward,
                           bool editable) {
  const AXNode* node = AdjacentSubtree(from, root, forward);
  while (node && !IsBoundary(*node)) {
    if (node->IsText()) {
      if (node->IsIgnored() || node->GetRole() != Role::kStaticText ||
          IsEditable(*node) != editable) {
        return nullptr;
      }
      return node;
    }
    if (!node->IsIgnored() &&
        (IsEditable(*node) != editable || !node->GetUnignoredChildCount())) {
      return nullptr;
    }
    const auto& children = node->GetAllChildren();
    if (children.empty()) {
      // An empty ignored wrapper contributes no text. Continue beyond it.
      node = AdjacentSubtree(*node, root, forward);
    } else {
      node = forward ? children.front().get() : children.back().get();
    }
  }
  return nullptr;
}

struct Run {
  Boxes boxes;
  // A local run can contain several boxes; segment each independently.
  bool local;
};

Run Collect(const AXNode& box, const AXNode& root) {
  const AXNode& parent = *box.GetParent();
  const bool editable = IsEditable(box);
  Segment center = ReadSegment(parent, box.GetIndexInParent(), editable);
  if (center.boxes.empty()) {
    return {{&box}, true};
  }
  if (!center.ordered) {
    return {std::move(center.boxes), true};
  }

  // Check the navigation boundary once per run, not at every sibling. If
  // AXPosition can't cross between the root's children, stay in the child
  // containing the box. The cache still belongs to the original scope.
  const AXNode* walk_root = &root;
  if ((center.reaches_start || center.reaches_end) &&
      root.GetChildCount() > 1 && !root.data().IsAtomicTextField() &&
      AXNodePosition::IsLeafNodeForTreePosition(root)) {
    walk_root = &parent;
    while (walk_root->GetParent() != &root) {
      walk_root = walk_root->GetParent();
    }
  }

  Boxes result;
  auto append_neighbors = [&](bool forward) {
    const AXNode* current = &parent;
    while ((current = AdjacentText(*current, *walk_root, forward, editable))) {
      const size_t count = current->GetChildCount();
      if (!count) {
        break;
      }
      Segment seg = ReadSegment(*current, forward ? 0 : count - 1, editable);
      // An unspecified direction must not bridge two different directions.
      if (!seg.ordered || seg.boxes.empty() ||
          seg.direction != center.direction) {
        break;
      }
      if (forward) {
        result.append_range(seg.boxes);
      } else {
        result.append_range(base::Reversed(seg.boxes));
      }
      if (!(forward ? seg.reaches_end : seg.reaches_start)) {
        break;
      }
    }
  };
  if (center.reaches_start) {
    append_neighbors(/*forward=*/false);
    // The backward walk appended nearest-first. Restore tree order before
    // appending the center and the boxes that follow it.
    std::ranges::reverse(result);
  }
  result.append_range(center.boxes);
  if (center.reaches_end) {
    append_neighbors(/*forward=*/true);
  }
  return {std::move(result), false};
}

}  // namespace

AXWordBoundaryCache::AXWordBoundaryCache(uint64_t generation)
    : generation_(generation) {}
AXWordBoundaryCache::~AXWordBoundaryCache() = default;

// static
AXWordBoundaryCache::Scope AXWordBoundaryCache::FindScope(const AXNode& box) {
  if (box.GetRole() != Role::kInlineTextBox || HasRawWords(box)) {
    return {nullptr, false};
  }
  const AXNode* text = box.GetParent();
  const AXNode* root = nullptr;
  bool local = !text || text->GetRole() != Role::kStaticText ||
               text->IsIgnored() || IsEditable(*text) != IsEditable(box) ||
               !CanJoin(box, IsEditable(box));
  // A platform leaf bounds the walk, not every word inside it. Check higher
  // ancestors for foreign subtrees or nested text even after finding a root.
  for (const AXNode* p = text; p; p = p->GetParent()) {
    // Blink stitches plugin updates under <embed> (kEmbeddedObject). Same-tree
    // children of <object> (kPluginObject) are Blink fallback HTML. The object
    // still bounds the run, but its text needs Blink's word rules.
    if (IsEmbeddingBoundary(*p) && p->GetRole() != Role::kPluginObject) {
      return {nullptr, false};
    }
    if (p != text) {
      local |= p->IsText() || p->IsLineBreak();
      // Blink can flatten a non-editable island into sibling inline wrappers
      // directly under an editor. Bound the walk at the editor, not at each
      // wrapper; AdjacentText still stops before an editable sibling.
      if (!root && (IsBoundary(*p) || !p->GetParent() ||
                    (!p->IsIgnored() && IsEditable(*p) != IsEditable(box)))) {
        root = p;
      }
    }
  }
  // An ancestor above the scope can force local segmentation without
  // invalidating the scope. Store local answers on the immediate parent,
  // which never owns a contextual run for this box.
  if (local || !root) {
    return {text ? text : &box, true};
  }
  return {root, false};
}

const AXWordOffsets& AXWordBoundaryCache::Get(const AXNode& box, Scope scope) {
  auto offsets_for = [this](const Entry& entry) -> const AXWordOffsets& {
    return runs_[entry.run][entry.index];
  };
  if (auto it = entries_.find(box.id()); it != entries_.end()) {
    return offsets_for(it->second);
  }
  Run run = scope.local ? Run{{&box}, true} : Collect(box, *scope.root);
  // Runs should be disjoint. If a neighbor already belongs to a cached run,
  // leave it there and compute just the queried box.
  if (std::ranges::any_of(run.boxes, [&](const AXNode* b) {
        return entries_.contains(b->id());
      })) {
    run = {{&box}, true};
  }
  std::u16string joined;
  std::vector<int32_t> box_ends_in_run;
  if (!run.local) {
    for (const AXNode* b : run.boxes) {
      auto text = base::UTF8ToUTF16(*BoxText(*b));
      // AX offsets are int32_t. If the run won't fit, segment each box alone.
      if (text.size() >
          static_cast<size_t>(std::numeric_limits<int32_t>::max()) -
              joined.size()) {
        run.local = true;
        break;
      }
      joined.append(text);
      box_ends_in_run.push_back(base::checked_cast<int32_t>(joined.size()));
    }
  }
  auto projected = base::HeapArray<AXWordOffsets>::WithSize(run.boxes.size());
  if (run.local) {
    for (size_t i = 0; i < run.boxes.size(); ++i) {
      auto raw = BoxText(*run.boxes[i]);
      if (raw) {
        ComputeBlinkCompatibleWordBoundaries(
            base::UTF8ToUTF16(*raw), projected[i].starts, projected[i].ends);
      }
    }
  } else {
    AXWordOffsets full;
    ComputeBlinkCompatibleWordBoundaries(joined, full.starts, full.ends);
    auto next_start = full.starts.begin();
    auto next_end = full.ends.begin();
    int32_t box_start = 0;
    for (size_t i = 0; i < box_ends_in_run.size(); ++i) {
      const int32_t box_end = box_ends_in_run[i];
      // At a shared box edge, a start belongs to the following box and an end
      // to the preceding box. Subtract box_start to get box-local offsets.
      while (next_start != full.starts.end() && *next_start < box_end) {
        projected[i].starts.push_back(*next_start - box_start);
        ++next_start;
      }
      while (next_end != full.ends.end() && *next_end <= box_end) {
        projected[i].ends.push_back(*next_end - box_start);
        ++next_end;
      }
      box_start = box_end;
    }
  }
  const uint32_t index = base::checked_cast<uint32_t>(runs_.size());
  runs_.push_back(std::move(projected));
  for (size_t i = 0; i < run.boxes.size(); ++i) {
    entries_.emplace(run.boxes[i]->id(),
                     Entry{index, base::checked_cast<uint32_t>(i)});
  }
  return offsets_for(entries_.at(box.id()));
}

}  // namespace ui
