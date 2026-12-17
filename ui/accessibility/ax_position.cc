// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_position.h"

#include <stdint.h>
#include <stdlib.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/stack.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/break_iterator.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/accessibility/ax_common.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_range.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_table_info.h"  // Defines AX_EXTRA_MAC_NODES.
#include "ui/accessibility/ax_text_attributes.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/gfx/utf16_indexing.h"

namespace ui {

std::optional<ax::mojom::OffsetType> ToOffsetType(AXPositionKind kind) {
  switch (kind) {
    case AXPositionKind::NULL_POSITION:
      return std::nullopt;
    case AXPositionKind::TREE_POSITION:
      return ax::mojom::OffsetType::kChild;
    case AXPositionKind::TEXT_POSITION:
      return ax::mojom::OffsetType::kText;
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNullPosition() {
  AXPositionInstance new_position(new AXPositionType());
  new_position->Initialize(AXPositionKind::NULL_POSITION, AXTreeIDUnknown(),
                           kInvalidAXNodeID, INVALID_INDEX, INVALID_OFFSET,
                           ax::mojom::TextAffinity::kDownstream);
  return new_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateTreePosition(const AXNode& anchor,
                                                           int child_index) {
  CHECK(anchor.tree(), base::NotFatalUntil::M163);
  // TODO(crbug.com/592975539): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK_NE(anchor.tree()->GetAXTreeID(), AXTreeIDUnknown());
  CHECK_NE(anchor.id(), kInvalidAXNodeID, base::NotFatalUntil::M163);

  AXPositionInstance new_position(new AXPositionType());
  new_position->Initialize(
      AXPositionKind::TREE_POSITION, anchor.tree()->GetAXTreeID(), anchor.id(),
      child_index, INVALID_OFFSET, ax::mojom::TextAffinity::kDownstream);
  return new_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateTreePositionAtStartOfAnchor(
    const AXNode& anchor) {
  // Initialize the child index:
  // - For a leaf, the child index will be BEFORE_TEXT.
  // - Otherwise the child index will be 0.
  int child_index = IsLeafNodeForTreePosition(anchor) ? BEFORE_TEXT : 0;
  return CreateTreePosition(anchor, child_index);
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateTreePositionAtEndOfAnchor(
    const AXNode& anchor) {
  // Initialize the child index to the anchor's child count.
  return CreateTreePosition(anchor, anchor.GetChildCountCrossingTreeBoundary());
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateTextPosition(
    const AXNode& anchor,
    int text_offset,
    ax::mojom::TextAffinity affinity) {
  CHECK(anchor.tree(), base::NotFatalUntil::M163);
  // TODO(crbug.com/582488072, crbug.com/583539818): CHECK-exclusion: Convert
  // to a CHECK once we are confident it won't be triggered.
  DCHECK_NE(anchor.tree()->GetAXTreeID(), AXTreeIDUnknown());
  CHECK_NE(anchor.id(), kInvalidAXNodeID, base::NotFatalUntil::M163);

  AXPositionInstance new_position(new AXPositionType());
  new_position->Initialize(AXPositionKind::TEXT_POSITION,
                           anchor.tree()->GetAXTreeID(), anchor.id(),
                           INVALID_INDEX, text_offset, affinity);
  return new_position;
}

template <class AXPositionType, class AXNodeType>
AXPosition<AXPositionType, AXNodeType>&
AXPosition<AXPositionType, AXNodeType>::operator=(const AXPosition& other) {
  AXPositionInstance clone = other.Clone();
  swap(*clone);
  return *this;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CloneWithDownstreamAffinity() const {
  if (!IsTextPosition()) {
    NOTREACHED() << "Only text positions have affinity.";
  }

  AXPositionInstance clone_with_downstream_affinity = Clone();
  clone_with_downstream_affinity->affinity_ =
      ax::mojom::TextAffinity::kDownstream;
  return clone_with_downstream_affinity;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CloneWithUpstreamAffinity() const {
  if (!IsTextPosition()) {
    NOTREACHED() << "Only text positions have affinity.";
  }

  AXPositionInstance clone_with_upstream_affinity = Clone();
  clone_with_upstream_affinity->affinity_ = ax::mojom::TextAffinity::kUpstream;
  return clone_with_upstream_affinity;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::SerializedPosition
AXPosition<AXPositionType, AXNodeType>::Serialize() {
  SerializedPosition result;
  result.kind = kind_;

  // A tree ID can be serialized as a 32-byte string.
  std::string tree_id_string = tree_id_.ToString();
  CHECK_LE(tree_id_string.size(), SerializedPosition::kMaxTreeIdLength,
           base::NotFatalUntil::M163);
  auto tree_id_span = base::as_writable_byte_span(result.tree_id);
  std::ranges::fill(tree_id_span, 0);
  tree_id_span.first(tree_id_string.size())
      .copy_from(base::as_byte_span(tree_id_string));

  result.anchor_id = anchor_id_;
  result.child_index = child_index_;
  result.text_offset = text_offset_;
  result.affinity = affinity_;
  return result;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::Unserialize(
    const SerializedPosition& serialization) {
  AXPositionInstance new_position(new AXPositionType());
  // Use initialize without validation because this is used by ATs that
  // used outdated information to generated a selection request.
  new_position->InitializeWithoutValidation(
      serialization.kind, AXTreeID::FromString(serialization.tree_id),
      serialization.anchor_id, serialization.child_index,
      serialization.text_offset, serialization.affinity);
  return new_position;
}

template <class AXPositionType, class AXNodeType>
std::string AXPosition<AXPositionType, AXNodeType>::ToString() const {
  std::string str;
  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return "NullPosition";
    case AXPositionKind::TREE_POSITION: {
      std::string str_child_index;
      if (child_index_ == BEFORE_TEXT) {
        str_child_index = "before_text";
      } else if (child_index_ == INVALID_INDEX) {
        str_child_index = "invalid";
      } else {
        str_child_index = base::NumberToString(child_index_);
      }
      str = "TreePosition tree_id=" + tree_id_.ToString() +
            " anchor_id=" + base::NumberToString(anchor_id_) +
            " child_index=" + str_child_index;
      break;
    }
    case AXPositionKind::TEXT_POSITION: {
      std::string str_text_offset;
      if (text_offset_ == INVALID_OFFSET) {
        str_text_offset = "invalid";
      } else {
        str_text_offset = base::NumberToString(text_offset_);
      }
      str = "TextPosition anchor_id=" + base::NumberToString(anchor_id_) +
            " text_offset=" + str_text_offset + " affinity=" +
            ui::ToString(static_cast<ax::mojom::TextAffinity>(affinity_));
      break;
    }
  }

  if (!IsTextPosition() || text_offset_ < 0 || text_offset_ > MaxTextOffset()) {
    return str;
  }

  const std::u16string& text = GetText();
  CHECK_GE(text_offset_, 0, base::NotFatalUntil::M163);
  const size_t max_text_offset = text.size();
  DCHECK_LE(text_offset_, static_cast<int>(max_text_offset)) << text;
  std::u16string annotated_text;
  if (text_offset_ == static_cast<int>(max_text_offset)) {
    annotated_text = text + u"<>";
  } else {
    // TODO(aleventhal) This extra casting is only necessary to satisfy a
    // compiler error that strangely occurs only when Initialize() contains
    // SnapToMaxTextOffsetIfBeyond().
    size_t unsigned_text_offset = static_cast<size_t>(text_offset_);
    annotated_text = text.substr(0, unsigned_text_offset) + u"<" +
                     text[unsigned_text_offset] + u">" +
                     text.substr(unsigned_text_offset + 1);
  }

  return str + " annotated_text=" + base::UTF16ToUTF8(annotated_text);
}

template <class AXPositionType, class AXNodeType>
std::string AXPosition<AXPositionType, AXNodeType>::ToDebugString() const {
  std::ostringstream str;
  str << "* Position: " << ToString();
  if (GetAnchor()) {
    str << "\n* Anchor node: " << *GetAnchor();
    if (IsTreePosition()) {
      str << "\n* AnchorChildCount(): " << AnchorChildCount()
          << "\n* IsLeaf(): " << IsLeaf();
    } else {
      str << "\n* TextOffset: " << text_offset()
          << "\n* MaxTextOffset: " << MaxTextOffset();
    }
  }
  if (GetManager()) {
    str << "\n* Tree: " << GetManager()->ax_tree()->data().ToString();
  }
  return str.str();
}

template <class AXPositionType, class AXNodeType>
AXTreeManager* AXPosition<AXPositionType, AXNodeType>::GetManager() const {
  return AXTreeManager::FromID(tree_id());
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsEmptyObject(const AXNode& node) {
  // A collapsed popup button that contains a menu list popup (i.e, the exact
  // subtree representation we get from a collapsed <select> element on
  // Windows) should not expose its descendants even though they are not
  // ignored.
  if (node.IsCollapsedMenuListSelect()) {
    return true;
  }

  // All anchor nodes that are empty leaf nodes should be treated as empty
  // objects. Empty leaf nodes are defined as nodes whose descendants are (A)
  // not exposed to any platform accessibility APIs and (B) do not contribute
  // any text to the tree's text representation. They may have unignored
  // descendants however. They do not have any text content, hence they are
  // empty from our perspective. For example, an empty text field may still
  // have an unignored generic container inside it.
  if (!node.IsEmptyLeaf()) {
    return false;
  }

  // While atomic text fields from web content have a text node descendant,
  // atomic text fields from Views don't. Their text value is set in the value
  // attribute of the text field node directly.
  if (node.IsView() && node.data().IsAtomicTextField() &&
      !node.GetValueForControl().empty()) {
    return false;
  }

  // One exception to the above rule that all empty leaf nodes are empty
  // objects in AXPosition are <embed> and <object> elements that have
  // children. They should not be treated as empty objects even when their
  // descendants are all ignored so that text navigation won't stop on such
  // nodes.
  ax::mojom::Role role = node.GetRole();
  if ((role == ax::mojom::Role::kEmbeddedObject ||
       role == ax::mojom::Role::kPluginObject) &&
      node.GetChildCountCrossingTreeBoundary()) {
    return false;
  }

  // Nodes that are skipped during text navigation should also be "empty
  // objects".
  //
  // Note that nodes that are skipped during text navigation could still have
  // positions anchored to them, e.g. for determining if a paragraph boundary
  // should be reported before or after such a node. Descending into the
  // children of such objects could add unnecessary extra text boundaries.
  if (node.IsIgnoredForTextNavigation()) {
    return true;
  }

  // Another exception to the rule that all leaf nodes in the accessibility
  // tree should be "empty objects" are kRootWebArea, kPdfRoot, kIframe,
  // kIframePresentational, and text nodes. We don't want text navigation to
  // stop on any of the above roles. On the other hand, nodes that only have
  // ignored children (e.g., a button that contains only an empty ignored div)
  // need to be treated as leaf nodes.
  //
  // Note that we have already determined that the anchor at this position
  // doesn't have an unignored child, making this a leaf tree or text
  // position, or a leaf's descendant.
  return (!IsPlatformDocument(role) && !IsIframe(role) && !node.IsText());
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsLeafNodeForTreePosition(
    const AXNode& node) {
  // Unignored text list markers expose text on their own, and all their
  // descendants are ignored. Make sure they are treated as leaves, not empty
  // containers.
  if (node.GetRole() == ax::mojom::Role::kListMarker && !node.IsIgnored() &&
      !node.GetUnignoredChildCountCrossingTreeBoundary()) {
    return true;
  }
  return !node.GetChildCountCrossingTreeBoundary() || IsEmptyObject(node);
}

template <class AXPositionType, class AXNodeType>
AXNode* AXPosition<AXPositionType, AXNodeType>::GetAnchor() const {
  if (tree_id_ == AXTreeIDUnknown() || anchor_id_ == kInvalidAXNodeID) {
    return nullptr;
  }

  const AXTreeManager* manager = GetManager();
  if (manager) {
    return manager->GetNode(anchor_id());
  }

  return nullptr;
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::GetAnchorSiblingCount() const {
  if (IsNullPosition()) {
    return 0;
  }

  AXPositionInstance parent_position = AsTreePosition()->CreateParentPosition(
      ax::mojom::MoveDirection::kBackward);
  if (!parent_position->IsNullPosition()) {
    return parent_position->AnchorChildCount();
  }

  return 0;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsIgnored() const {
  if (IsNullPosition()) {
    return false;
  }

  CHECK(GetAnchor(), base::NotFatalUntil::M163);
  // If this position is anchored to an ignored node, then consider this
  // position to be ignored.
  if (GetAnchor()->IsIgnored()) {
    return true;
  }

  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      NOTREACHED();
    case AXPositionKind::TREE_POSITION: {
      // If this is a "before text" or an "after text" tree position, it's
      // pointing to the anchor itself, which we've determined to be
      // unignored.
      DCHECK(child_index_ == BEFORE_TEXT ||
             child_index_ == AnchorChildCount() || !IsLeaf())
          << "Leaf nodes can only have a position before or after, so they "
             "must have a child index of BEFORE_TEXT or AnchorChildCount(): "
          << ToString() << "  AnchorChildCount(): " << AnchorChildCount();
      DCHECK(child_index_ != BEFORE_TEXT || IsLeaf())
          << "Non-leaf nodes cannot have a position of BEFORE_TEXT: "
          << *GetAnchor();
      if (child_index_ == BEFORE_TEXT || IsLeaf()) {
        return false;
      }

      // If this position is an "after children" position, consider the
      // position to be ignored if the last child is ignored. This is because
      // the last child will not be visible in the unignored tree.
      //
      // For example, in the following tree if the position is not adjusted,
      // the resulting position would erroneously point before the second
      // child in the unignored subtree rooted at the last child.
      //
      // 1 kRootWebArea
      // ++2 kGenericContainer ignored
      // ++++3 kStaticText "Line 1."
      // ++++4 kStaticText "Line 2."
      //
      // Tree position anchor=kGenericContainer, child_index=1.
      //
      // Alternatively, if there is a node at the position pointed to by
      // "child_index_", i.e. this position is neither a leaf position nor an
      // "after children" position, consider this tree position to be ignored
      // if the child node is ignored.
      int adjusted_child_index =
          child_index_ != AnchorChildCount() ? child_index_ : child_index_ - 1;
      AXPositionInstance child_position =
          CreateChildPositionAt(adjusted_child_index);
      // TODO(crbug.com/582758121): CHECK-exclusion: Convert to a CHECK once
      // we are confident it won't be triggered.
      DCHECK(child_position && !child_position->IsNullPosition());
      return child_position->IsNullPosition() ||
             child_position->GetAnchor()->IsIgnored();
    }
    case AXPositionKind::TEXT_POSITION:
      // If the corresponding leaf position is ignored, the current text
      // offset will point to ignored text. Therefore, consider this position
      // to be ignored.
      if (!IsLeaf()) {
        return AsLeafTreePosition()->IsIgnored();
      }
      return false;
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsNullPosition() const {
  return kind_ == AXPositionKind::NULL_POSITION || !GetAnchor();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsTreePosition() const {
  return GetAnchor() && kind_ == AXPositionKind::TREE_POSITION;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsLeafTreePosition() const {
  return IsTreePosition() && IsLeaf();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsTextPosition() const {
  return GetAnchor() && kind_ == AXPositionKind::TEXT_POSITION;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsLeafTextPosition() const {
  return IsTextPosition() && IsLeaf();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsLeaf() const {
  if (IsNullPosition()) {
    return false;
  }

  AXNode* anchor = GetAnchor();
  CHECK(anchor, base::NotFatalUntil::M163);

  return IsLeafNodeForTreePosition(*anchor);
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsValid() const {
  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return tree_id_ == AXTreeIDUnknown() && anchor_id_ == kInvalidAXNodeID &&
             child_index_ == INVALID_INDEX && text_offset_ == INVALID_OFFSET &&
             affinity_ == ax::mojom::TextAffinity::kDownstream;
    case AXPositionKind::TREE_POSITION:
      if (!GetAnchor()) {
        return false;
      }

      // The `BEFORE_TEXT` constant is only needed on leaf positions because
      // on any other position a `child_index_` of 0 could be used. On leaf
      // positions, however, often there are no child nodes and so a
      // `child_index_` of 0 would confusingly indicate both a "before text"
      // as well as an "after text" position. Note that some leaf positions,
      // e.g. positions in empty objects, do have children.
      if (IsLeaf()) {
        // Leaf nodes can only have a position before or after, so they must
        // have a child index of BEFORE_TEXT or AnchorChildCount().
        return child_index_ == BEFORE_TEXT ||
               child_index_ == AnchorChildCount();
      }

      return child_index_ >= 0 && child_index_ <= AnchorChildCount();
    case AXPositionKind::TEXT_POSITION:
      if (!GetAnchor()) {
        return false;
      }

      // For performance reasons we skip any validation of the text offset
      // that involves retrieving the anchor's text, if the offset is set to
      // 0, because 0 is frequently used and always valid regardless of the
      // actual text.
      return text_offset_ == 0 ||
             (text_offset_ > 0 && text_offset_ <= MaxTextOffset());
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfAnchor() const {
  if (!GetAnchor()) {
    return false;
  }
  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      if (IsLeaf()) {
        return child_index_ == BEFORE_TEXT;
      }
      return child_index_ == 0;
    case AXPositionKind::TEXT_POSITION:
      return text_offset_ == 0;
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfAnchor() const {
  if (!GetAnchor()) {
    return false;
  }
  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      // A few positions are anchored to nodes that have children but we want
      // to treat them as leaf positions. An example is an empty text field;
      // it often has empty unignored divs coming from Blink inside it.
      return child_index_ == AnchorChildCount();
    case AXPositionKind::TEXT_POSITION:
      return text_offset_ == MaxTextOffset();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfWord() const {
  AXPositionInstance text_position;
  if (!AtEndOfAnchor()) {
    // We could get a leaf text position at the end of its anchor, where word
    // start offsets would surely not be present. In such cases, we need to
    // normalize to the start of the next leaf anchor. We avoid making this
    // change when we are at the end of our anchor because this could
    // effectively shift the position forward.
    text_position = AsLeafTextPositionBeforeCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> word_starts =
          text_position->GetWordStartOffsets();
      return std::ranges::contains(word_starts,
                                   int32_t{text_position->text_offset_});
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfWord() const {
  AXPositionInstance text_position;
  if (!AtStartOfAnchor()) {
    // We could get a leaf text position at the start of its anchor, where
    // word end offsets would surely not be present. In such cases, we need to
    // normalize to the end of the previous leaf anchor. We avoid making this
    // change when we are at the start of our anchor because this could
    // effectively shift the position backward.
    text_position = AsLeafTextPositionAfterCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> word_ends = text_position->GetWordEndOffsets();
      return std::ranges::contains(word_ends,
                                   int32_t{text_position->text_offset_});
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfLine() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION:
      // We treat a position after some white space that is not connected to
      // any node after it via "next on line ID", to be equivalent to a
      // position before the next line, and therefore as being at start of
      // line.
      //
      // We assume that white space, including but not limited to hard line
      // breaks, might be used to separate lines. For example, an inline text
      // box with just a single space character inside it can be used to
      // represent a soft line break. If an inline text box containing white
      // space separates two lines, it should always be connected to the first
      // line via "kPreviousOnLineId". This is guaranteed by the renderer. If
      // there are multiple line breaks separating the two lines, then only
      // the first line break is connected to the first line via
      // "kPreviousOnLineId".
      //
      // Sometimes there might be an inline text box with a single space in it
      // at the end of a text field. We should not mark positions that are at
      // the end of text fields, or in general at the end of their anchor, as
      // being at the start of line, except when that anchor is an inline text
      // box that is in the middle of a text span. Note that in most but not
      // all cases, the parent of an inline text box is a static text object,
      // whose end signifies the end of the text span. One exception is line
      // breaks.
      if (text_position->AtEndOfAnchor() && !text_position->AtEndOfTextSpan() &&
          text_position->IsInWhiteSpace() &&
          text_position->GetNextOnLineID() == kInvalidAXNodeID) {
        return true;
      }

      // If the anchor is ignored, then by default it will not have a
      // PreviousOnLineID set since we only set this on unignored nodes.
      // However, it could still have something previous to it on the same
      // line, like for example if we have some text on the same line, and a
      // text node in the middle is set to aria-hidden.
      return text_position->GetPreviousOnLineID() == kInvalidAXNodeID &&
             text_position->AtStartOfAnchor() &&
             !text_position->GetAnchor()->IsIgnored();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfLine() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION:
      // Text positions on objects with no text should not be considered at
      // end of line because the empty position may share a text offset with
      // a non-empty text position in which case the end of line iterators
      // must move to the line end of the non-empty content. Specified next
      // line IDs are ignored.
      if (text_position->MaxTextOffset() == 0) {
        return false;
      }

      // If affinity has been used to specify whether the caret is at the end
      // of a line or at the start of the next one, this should have been
      // reflected in the leaf text position we got via "AsLeafTextPosition".
      // If affinity had been set to upstream, the leaf text position should
      // be pointing to the end of the inline text box that ends the first
      // line. If it had been set to downstream, the leaf text position should
      // be pointing to the start of the inline text box that starts the
      // second line.
      //
      // In other cases, we assume that white space, including but not limited
      // to hard line breaks, might be used to separate lines. For example, an
      // inline text box with just a single space character inside it can be
      // used to represent a soft line break. If an inline text box containing
      // white space separates two lines, it should always be connected to the
      // first line via "kPreviousOnLineId". This is guaranteed by the
      // renderer. If there are multiple line breaks separating the two lines,
      // then only the first line break is connected to the first line via
      // "kPreviousOnLineId".
      //
      // We don't treat a position that is at the start of white space that is
      // on a line by itself as being at the end of the line. This is in order
      // to enable screen readers to recognize and announce blank lines
      // correctly. However, we do treat positions at the start of white space
      // that end a line of text as being at the end of that line. We also
      // treat positions at the end of white space that is on a line by
      // itself, i.e. on a blank line, as being at the end of that line.
      //
      // Sometimes there might be an inline text box with a single space in it
      // at the end of a text field. We should mark positions that are at the
      // end of text fields, or in general at the end of an anchor with no
      // "kNextOnLineId", as being at end of line, except when that anchor is
      // an inline text box that is in the middle of a text span. Note that
      // in most but not all cases, the parent of an inline text box is a
      // static text object, whose end signifies the end of the text span. One
      // exception is line breaks.
      if (text_position->GetNextOnLineID() == kInvalidAXNodeID) {
        return (!text_position->AtEndOfTextSpan() &&
                text_position->IsInWhiteSpace() &&
                text_position->GetPreviousOnLineID() != kInvalidAXNodeID)
                   ? text_position->AtStartOfAnchor()
                   : text_position->AtEndOfAnchor();
      }

      // The current anchor might be followed by a soft line break.
      return text_position->AtEndOfAnchor() &&
             text_position->CreateNextLeafTextPosition()->AtEndOfLine();
  }
}

template <class AXPositionType, class AXNodeType>
AXBoundaryType
AXPosition<AXPositionType, AXNodeType>::GetFormatStartBoundaryType() const {
  // Since formats are stored on text anchors, the start of a format boundary
  // must be at the start of an anchor.
  if (IsNullPosition() || !AtStartOfAnchor()) {
    return AXBoundaryType::kNone;
  }

  // Treat the first iterable node as a format boundary.
  if (CreatePreviousLeafTreePosition(
          base::BindRepeating(&AbortMoveAtRootBoundary))
          ->IsNullPosition()) {
    return AXBoundaryType::kContentStart;
  }

  // Ignored positions cannot be format boundaries.
  if (IsIgnored()) {
    return AXBoundaryType::kNone;
  }

  // Iterate over anchors until a format boundary is found. This will return a
  // null position upon crossing a boundary. Make sure the previous position
  // is not on an ignored node.
  AXPositionInstance previous_position = Clone();
  do {
    previous_position = previous_position->CreatePreviousLeafTreePosition(
        base::BindRepeating(&AbortMoveAtFormatBoundary));
  } while (previous_position->IsIgnored());

  if (previous_position->IsNullPosition()) {
    return AXBoundaryType::kUnitBoundary;
  }

  return AXBoundaryType::kNone;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfFormat() const {
  AXPositionInstance text_position = AsLeafTextPosition();

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> format_starts =
          text_position->GetFormatStartOffsets();
      if (format_starts.size() <= 1) {
        return GetFormatStartBoundaryType() != AXBoundaryType::kNone;
      }
      if (!std::ranges::contains(format_starts,
                                 int32_t{text_position->text_offset_})) {
        return false;
      }
      // Offset 0 is always in the format start offsets list, but it only
      // represents an actual format boundary if there is an inter-node
      // boundary (e.g. content start or different text attributes from the
      // previous node). This handles wrapped InlineTextBoxes that share the
      // same format as their previous sibling.
      if (text_position->text_offset_ == 0) {
        return GetFormatStartBoundaryType() != AXBoundaryType::kNone;
      }
      return true;
    }
  }
}

template <class AXPositionType, class AXNodeType>
AXBoundaryType
AXPosition<AXPositionType, AXNodeType>::GetFormatEndBoundaryType() const {
  // Since formats are stored on text anchors, the end of a format break must
  // be at the end of an anchor.
  if (IsNullPosition() || !AtEndOfAnchor()) {
    return AXBoundaryType::kNone;
  }

  // Treat the last iterable node as a format boundary
  if (CreateNextLeafTreePosition(base::BindRepeating(&AbortMoveAtRootBoundary))
          ->IsNullPosition()) {
    return AXBoundaryType::kContentEnd;
  }

  // Ignored positions cannot be format boundaries.
  if (IsIgnored()) {
    return AXBoundaryType::kNone;
  }

  // Iterate over anchors until a format boundary is found. This will return a
  // null position upon crossing a boundary. Make sure the next position is
  // not on an ignored node.
  AXPositionInstance next_position = Clone();
  do {
    next_position = next_position->CreateNextLeafTreePosition(
        base::BindRepeating(&AbortMoveAtFormatBoundary));
  } while (next_position->IsIgnored());

  if (next_position->IsNullPosition()) {
    return AXBoundaryType::kUnitBoundary;
  }

  return AXBoundaryType::kNone;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfFormat() const {
  AXPositionInstance text_position = AsLeafTextPosition();

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> format_ends =
          text_position->GetFormatEndOffsets();
      if (format_ends.size() <= 1) {
        return GetFormatEndBoundaryType() != AXBoundaryType::kNone;
      }
      if (!std::ranges::contains(format_ends,
                                 int32_t{text_position->text_offset_})) {
        return false;
      }
      // text_length is always in the format end offsets list, but it only
      // represents an actual format boundary if there is an inter-node
      // boundary (e.g. content end or different text attributes from the
      // next node). This handles wrapped InlineTextBoxes that share the
      // same format as their next sibling.
      if (text_position->AtEndOfAnchor()) {
        return GetFormatEndBoundaryType() != AXBoundaryType::kNone;
      }
      return true;
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfSentence() const {
  AXPositionInstance text_position;
  if (!AtEndOfAnchor()) {
    // We could get a leaf text position at the end of its anchor, where
    // sentence start offsets would surely not be present. In such cases, we
    // need to normalize to the start of the next leaf anchor. We avoid making
    // this change when we are at the end of our anchor because this could
    // effectively shift the position forward.
    text_position = AsLeafTextPositionBeforeCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> sentence_starts =
          text_position->GetAnchor()->GetIntListAttribute(
              ax::mojom::IntListAttribute::kSentenceStarts);
      return std::ranges::contains(sentence_starts,
                                   int32_t{text_position->text_offset_});
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfSentence() const {
  AXPositionInstance text_position;
  if (!AtStartOfAnchor()) {
    // We could get a leaf text position at the start of its anchor, where
    // sentence end offsets would surely not be present. In such cases, we
    // need to normalize to the end of the previous leaf anchor. We avoid
    // making this change when we are at the start of our anchor because this
    // could effectively shift the position backward.
    text_position = AsLeafTextPositionAfterCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      base::span<const int32_t> sentence_ends =
          text_position->GetAnchor()->GetIntListAttribute(
              ax::mojom::IntListAttribute::kSentenceEnds);
      return std::ranges::contains(sentence_ends,
                                   int32_t{text_position->text_offset_});
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfParagraph() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      // 1. The current leaf text position must be at the start of an anchor,
      // or after a '\n' character if white space is preserved (e.g. when
      // using <pre>...</pre>, or when in an ARIA label), but not before a
      // '\n' character in a <br> element unless multiple consecutive <br>
      // elements are present and so empty paragraphs have been created.
      //
      // Note that, in theory, `!AtStartOfAnchor()` implies that
      // `MaxTextOffset()` > 0 and `text_offset()` > 0. Therefore,
      // `text_position->GetText().at(text_position->text_offset_ - 1)` should
      // always be valid. However, as reported by https://crbug.com/1379716,
      // this logic appears to have flaws.
      //
      // TODO(accessibility): Investigate what are these edge cases that lead
      // to have a `text_offset_` greater than or equal to the `text` length.
      if (!text_position->AtStartOfAnchor()) {
        if (!text_position->IsPointingToLineBreak()) {
          const std::u16string text = text_position->GetText();
          if (static_cast<size_t>(text_position->text_offset_) <
                  text.length() &&
              text.at(text_position->text_offset_) == '\n') {
            return true;
          }
        }
        return false;
      }

      // 2. Either (a) the current leaf text position is the first leaf text
      // position in the whole content, or (b) there is a line breaking object
      // between it and the previous leaf text position including any <br>
      // element.
      //
      // Search for the previous text position within the current paragraph,
      // using the paragraph boundary abort predicate. If a valid position was
      // found, then this position cannot be the start of a paragraph. The
      // predicate will return a null position when an anchor movement would
      // cross a paragraph boundary, or the start of content has been reached.
      const AbortMovePredicate abort_move_predicate =
          base::BindRepeating(&AbortMoveAtParagraphBoundary,
                              ax::mojom::TextBoundary::kParagraphStart);
      return text_position->CreatePreviousLeafTextPosition(abort_move_predicate)
          ->IsNullPosition();
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfParagraph() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      // 1. The current leaf text position must be at the end of an anchor, or
      // before a '\n' character if white space is preserved (e.g. when using
      // <pre>...</pre>, or when in an ARIA label), but not after a '\n'
      // character in a <br> element unless multiple consecutive <br> elements
      // are present and so empty paragraphs have been created.
      //
      // Note that, in theory, `!AtEndOfAnchor()` implies
      // `AtStartOfAnchor()` != `AtEndOfAnchor()` which in turn implies that
      // `MaxTextOffset()` > 0 and `text_offset()` < `MaxTextOffset()`.
      // Therefore, `text_position->GetText().at(text_position->text_offset_)`
      // should always be valid. However, as reported by
      // https://crbug.com/1379716, this logic appears to have flaws.
      //
      // TODO(accessibility): Investigate what are these edge cases that lead
      // to have a `text_offset_` greater than or equal to the `text` length.
      if (!text_position->AtEndOfAnchor()) {
        if (!text_position->IsPointingToLineBreak()) {
          const std::u16string text = text_position->GetText();
          if (static_cast<size_t>(text_position->text_offset_) <
                  text.length() &&
              text.at(text_position->text_offset_) == '\n') {
            return true;
          }
        }
        return false;
      }

      // 2. Either (a) the current leaf text position is the last leaf text
      // position in the whole content, or (b) there is a line breaking object
      // between it and the next leaf text position, including any <br>
      // element.
      //
      // Search for the next text position within the current paragraph, using
      // the paragraph boundary abort predicate. If a valid position was
      // found, then this position cannot be the end of a paragraph. The
      // predicate will return a null position when an anchor movement would
      // cross a paragraph boundary, or the end of content has been reached.
      const AbortMovePredicate abort_move_predicate =
          base::BindRepeating(&AbortMoveAtParagraphBoundary,
                              ax::mojom::TextBoundary::kParagraphEnd);
      return text_position->CreateNextLeafTextPosition(abort_move_predicate)
          ->IsNullPosition();
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfInlineBlock() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      if (text_position->AtStartOfAnchor()) {
        AXPositionInstance previous_position =
            text_position->CreatePreviousLeafTreePosition();

        // Check that this position is not the start of the first anchor.
        if (!previous_position->IsNullPosition()) {
          previous_position = text_position->CreatePreviousLeafTreePosition(
              base::BindRepeating(&AbortMoveAtStartOfInlineBlock));

          // If we get a null position here it means we have crossed an inline
          // block's start, thus this position is located at such start.
          if (previous_position->IsNullPosition()) {
            return true;
          }
        }
      }
      if (text_position->AtEndOfAnchor()) {
        AXPositionInstance next_position =
            text_position->CreateNextLeafTreePosition();

        // Check that this position is not the end of the last anchor.
        if (!next_position->IsNullPosition()) {
          next_position = text_position->CreateNextLeafTreePosition(
              base::BindRepeating(&AbortMoveAtStartOfInlineBlock));

          // If we get a null position here it means we have crossed an inline
          // block's start, thus this position is located at such start.
          if (next_position->IsNullPosition()) {
            return true;
          }
        }
      }
      return false;
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfPage() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      if (!text_position->AtStartOfAnchor()) {
        return false;
      }

      // Search for the previous text position within the current page,
      // using the page boundary abort predicate.
      // If a valid position was found, then this position cannot be
      // the start of a page.
      // This will return a null position when an anchor movement would
      // cross a page boundary, or the start of content was reached.
      AXPositionInstance previous_text_position =
          text_position->CreatePreviousLeafTextPosition(
              base::BindRepeating(&AbortMoveAtPageBoundary));
      return previous_text_position->IsNullPosition();
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfPage() const {
  AXPositionInstance text_position = AsLeafTextPosition();
  switch (text_position->kind_) {
    case AXPositionKind::NULL_POSITION:
      return false;
    case AXPositionKind::TREE_POSITION:
      NOTREACHED();
    case AXPositionKind::TEXT_POSITION: {
      if (!text_position->AtEndOfAnchor()) {
        return false;
      }

      // Search for the next text position within the current page,
      // using the page boundary abort predicate.
      // If a valid position was found, then this position cannot be
      // the end of a page.
      // This will return a null position when an anchor movement would
      // cross a page boundary, or the end of content was reached.
      AXPositionInstance next_text_position =
          text_position->CreateNextLeafTextPosition(
              base::BindRepeating(&AbortMoveAtPageBoundary));
      return next_text_position->IsNullPosition();
    }
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfAXTree() const {
  if (IsNullPosition() || !AtStartOfAnchor()) {
    return false;
  }

  AXPositionInstance previous_anchor = CreatePreviousAnchorPosition();
  // The start of the whole content should also be the start of an AXTree.
  if (previous_anchor->IsNullPosition()) {
    return true;
  }

  return previous_anchor->tree_id() != tree_id();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfAXTree() const {
  if (IsNullPosition() || !IsLeaf() || !AtEndOfAnchor()) {
    return false;
  }

  return *CreatePositionAtEndOfAXTree() == *this;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfContent() const {
  if (IsNullPosition() || !AtStartOfAnchor()) {
    return false;
  }

  return *CreatePositionAtStartOfContent() == *this;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfContent() const {
  if (IsNullPosition() || !AtEndOfAnchor()) {
    return false;
  }

  return *CreatePositionAtEndOfContent() == *this;
}

template <class AXPositionType, class AXNodeType>
AXNode* AXPosition<AXPositionType, AXNodeType>::LowestCommonAnchor(
    const AXPosition& other) const {
  if (IsNullPosition() || other.IsNullPosition()) {
    return nullptr;
  }
  if (GetAnchor() == other.GetAnchor()) {
    return GetAnchor();
  }

  base::stack<AXNode*> our_ancestors = GetAncestorAnchors();
  base::stack<AXNode*> other_ancestors = other.GetAncestorAnchors();

  AXNode* common_anchor = nullptr;
  while (!our_ancestors.empty() && !other_ancestors.empty() &&
         our_ancestors.top() == other_ancestors.top()) {
    common_anchor = our_ancestors.top();
    our_ancestors.pop();
    other_ancestors.pop();
  }
  return common_anchor;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::LowestCommonAncestorPosition(
    const AXPosition& other,
    ax::mojom::MoveDirection move_direction) const {
  return CreateAncestorPosition(LowestCommonAnchor(other), move_direction);
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateAncestorPosition(
    const AXNode* ancestor_anchor,
    ax::mojom::MoveDirection move_direction) const {
  if (!ancestor_anchor) {
    return CreateNullPosition();
  }

  AXPositionInstance ancestor_position = Clone();
  while (!ancestor_position->IsNullPosition() &&
         ancestor_position->GetAnchor() != ancestor_anchor) {
    ancestor_position = ancestor_position->CreateParentPosition(move_direction);
  }
  return ancestor_position;
}

template <class AXPositionType, class AXNodeType>
std::optional<int>
AXPosition<AXPositionType, AXNodeType>::GetTextOffsetInAncestor(
    const AXNode* ancestor_anchor,
    ax::mojom::MoveDirection move_direction) const {
  AXPositionInstance ancestor_position =
      AsTextPosition()->CreateAncestorPosition(ancestor_anchor, move_direction);
  if (ancestor_position->IsNullPosition()) {
    return std::nullopt;
  }
  return ancestor_position->text_offset();
}

template <class AXPositionType, class AXNodeType>
const AXNode*
AXPosition<AXPositionType, AXNodeType>::GetNonemptyInlineTextBoxParent() const {
  const AXNode* anchor = GetAnchor();
  if (!anchor || anchor->GetRole() != ax::mojom::Role::kInlineTextBox ||
      anchor->IsIgnored() || MaxTextOffset() <= 0) {
    return nullptr;
  }
  const AXNode* parent = anchor->GetParent();
  return parent && parent->GetRole() == ax::mojom::Role::kStaticText ? parent
                                                                     : nullptr;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsValidPosition() const {
  AXPositionInstance position = Clone();
  switch (position->kind_) {
    case AXPositionKind::NULL_POSITION:
      // We avoid cloning to ensure that all fields will be valid.
      return CreateNullPosition();
    case AXPositionKind::TREE_POSITION: {
      if (!position->GetAnchor()) {
        return CreateNullPosition();
      }

      const AXNode* leaf_node = GetEmptyObjectAncestorNode();
      if (!leaf_node && position->IsLeaf()) {
        // If there is no empty object ancestor, but the current position's
        // anchor is a leaf, then use the same anchor, as it will be valid
        // as long as a valid offset is used.
        leaf_node = position->GetAnchor();
      }
      if (leaf_node) {
        // In this class, we define the empty node as a leaf node (see
        // `AXNode::IsLeaf()`) that doesn't have any content. On certain
        // platforms, and so that such nodes will act as a character and a
        // word boundary, we insert an "embedded object replacement character"
        // in their text contents. This character is a string of length
        // `AXNode::kEmbeddedObjectCharacterLengthUTF16`. For example, an
        // empty text field should act as a character and a word boundary when
        // a screen reader user tries to navigate through it, otherwise the
        // text field would be missed by the user.
        //
        // Since we just explained that on certain platforms empty leaf nodes
        // expose the "embedded object replacement character" in their text
        // contents, and since we assume that all text is found only on leaf
        // nodes, we should hide any descendants. Thus, a position on a
        // descendant of an empty object is defined as invalid. To make it
        // valid we move the position from the descendant to the empty leaf
        // node itself. Otherwise, character and word navigation won't work
        // properly.
        AXPositionInstance new_position =
            position->child_index() == BEFORE_TEXT
                ? CreateTreePositionAtStartOfAnchor(*leaf_node)
                : CreateTreePositionAtEndOfAnchor(*leaf_node);
        // TODO(crbug.com/582680643): CHECK-exclusion: Convert to a CHECK once
        // we are confident it won't be triggered.
        DCHECK(new_position->IsLeaf());
        return new_position;
      }

      CHECK(!position->IsLeaf(), base::NotFatalUntil::M163);
      // Not a leaf: use a child index from 0 to AnchorChilkdCount().
      if (position->child_index_ == BEFORE_TEXT) {
        position->child_index_ = 0;
        return position;
      }

      CHECK_GE(position->child_index_, 0, base::NotFatalUntil::M163);
      if (position->child_index_ > position->AnchorChildCount()) {
        position->child_index_ = position->AnchorChildCount();
      }
      break;
    }
    case AXPositionKind::TEXT_POSITION: {
      if (!position->GetAnchor()) {
        return CreateNullPosition();
      }

      // An empty text field can be its own empty-object ancestor. Positions
      // on that anchor still use normal offset clamping.
      const AXNode* empty_object_node = GetEmptyObjectAncestorNode();
      if (empty_object_node && empty_object_node != position->GetAnchor()) {
        // This is needed because an empty object as defined in this class can
        // have descendants that should not be exposed. See comment above in
        // similar implementation for AXPositionKind::TREE_POSITION.
        //
        // We set the |text_offset_| to either 0 or (on certain platforms) the
        // length of the embedded object character here because the
        // `MaxTextOffset()` of an empty object on those platforms is
        // `AXNode::kEmbeddedObjectCharacterLengthUTF16`. If the invalid
        // position was already at the start of the node, we set it to 0.
        AXPositionInstance valid_position = CreateTextPosition(
            *empty_object_node,
            /* text_offset */ 0, ax::mojom::TextAffinity::kDownstream);
        if (position->text_offset() > 0) {
          return valid_position->CreatePositionAtEndOfAnchor();
        }
        return std::move(valid_position);
      }

      if (position->text_offset_ <= 0) {
        // 0 is always a valid offset, so skip calling MaxTextOffset in that
        // case.
        position->text_offset_ = 0;
        position->affinity_ = ax::mojom::TextAffinity::kDownstream;
      } else {
        int max_text_offset = position->MaxTextOffset();
        if (position->text_offset_ > max_text_offset) {
          position->text_offset_ = max_text_offset;
          position->affinity_ = ax::mojom::TextAffinity::kDownstream;
        }
      }
      break;
    }
  }
  DCHECK(position->IsValid()) << *position;
  return position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsTreePosition() const {
  if (IsNullPosition() || IsTreePosition()) {
    return Clone();
  }

  AXPositionInstance copy = Clone();
  // TODO(crbug.com/583004279): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK_GE(copy->text_offset_, 0);
  // Note that by design, `AXPosition::IsLeaf()` excludes the text found in
  // ignored subtrees from the accessibility tree's text representation. (See
  // `AXNode::IsEmptyLeaf()`.)
  if (copy->IsLeaf()) {
    // Even though leaf positions are generally not anchored to a node with a
    // lot of descendants, still, there is the possibility that the leaf node
    // is a text field with a large amount of text. We avoid computing
    // `MaxTextOffset()` unless it is really necessary.
    if (copy->text_offset_ == 0) {
      copy->child_index_ = BEFORE_TEXT;
    } else {
      const int max_text_offset = copy->MaxTextOffset();
      copy->child_index_ = copy->text_offset_ != max_text_offset
                               ? BEFORE_TEXT
                               : AnchorChildCount();
    }

    copy->kind_ = AXPositionKind::TREE_POSITION;
    CHECK(copy->IsValid(), base::NotFatalUntil::M163);
    return copy;
  }

  // We stop at the first child that we can reach with the current text
  // offset. We do not attempt to validate `MaxTextOffset()` in case it
  // doesn't match the total length of all our children. This may happen if,
  // for example, there is a bug in the internal accessibility tree we get
  // from the renderer. In contrast, the current offset could not be greater
  // than the length of all our children because the position would have been
  // invalid.
  //
  // Note that even though ignored children should not contribute any text
  // content or hypertext to the tree's text representation, we have to
  // include them because they might contain unignored descendants. We only
  // exclude them if they are both ignored and contain no text content or
  // hypertext. The latter is to avoid, as much as we can, the possibility
  // that an unignored position will turn into an ignored one after calling
  // this method.

  int child_index = 0;
  for (int current_offset = 0; child_index < copy->AnchorChildCount();
       ++child_index) {
    AXPositionInstance child = copy->CreateChildPositionAt(child_index);
    CHECK(!child->IsNullPosition(), base::NotFatalUntil::M163);

    // If the text offset falls on the boundary between two adjacent children,
    // we look at the affinity to decide whether to place the tree position on
    // the first child vs. the second child. Upstream affinity would always
    // choose the first child, whilst downstream affinity the second. This
    // also has implications when converting the resulting tree position back
    // to a text position. In that case, maintaining an upstream affinity
    // would place the text position at the end of the first child, whilst
    // maintaining a downstream affinity will place the text position at the
    // beginning of the second child. This is vital for text positions on soft
    // line breaks, as well as text positions before and after character, to
    // work properly.
    //
    // Note that in this context "adjacent children" excludes ignored
    // children. Note also that children with no text content or no hypertext
    // are not skipped, otherwise the following situation will produce an
    // erroneous tree position:
    // ++kTextField contenteditable=true "" (empty)
    // ++++kStaticText "\n" ignored
    // ++++++kInlineTextBox "\n" ignored
    // ++++kStaticText "" (empty)
    // ++++++kInlineTextOffset "" (empty)
    // TextPosition anchor=kTextField text_offset=0 affinity=downstream
    // AsTreePosition should produce:
    // TreePosition anchor=kTextField child_index=1, and not child_index=0 or
    // child_index=2
    //
    // See also `CreateLeafTextPositionBeforeCharacter` and
    // `CreateLeafTextPositionAfterCharacter`.

    const int child_length = child->MaxTextOffsetInParent();
    const bool contributes_no_text_in_parent = !child_length;
    const bool is_anchor_unignored = !child->GetAnchor()->IsIgnored();
    if (copy->text_offset_ >= current_offset &&
        (copy->text_offset_ < (current_offset + child_length) ||
         ((copy->affinity_ == ax::mojom::TextAffinity::kUpstream ||
           (contributes_no_text_in_parent && is_anchor_unignored)) &&
          copy->text_offset_ == (current_offset + child_length)))) {
      break;
    }

    current_offset += child_length;
  }

  copy->child_index_ = child_index;
  copy->kind_ = AXPositionKind::TREE_POSITION;
  return copy;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsLeafTreePosition() const {
  if (IsNullPosition() || IsLeaf()) {
    return AsTreePosition();
  }

  // If our text offset is greater than 0, or if our affinity is set to
  // upstream, we need to ensure that text offset and affinity will be taken
  // into consideration during our descend to the leaves. Switching to a tree
  // position early in this case will potentially lose information, so we
  // descend using a text position instead.
  //
  // We purposely don't check whether this position is a text position, to
  // allow for the possibility that this position has recently been converted
  // from a text to a tree position and text offset or affinity information
  // has been left intact.
  if (text_offset_ > 0 || affinity_ == ax::mojom::TextAffinity::kUpstream) {
    return AsLeafTextPosition()->AsTreePosition();
  }

  AXPositionInstance tree_position = AsTreePosition();
  do {
    if (tree_position->AtEndOfAnchor()) {
      tree_position =
          tree_position->CreateChildPositionAt(tree_position->child_index_ - 1)
              ->CreatePositionAtEndOfAnchor();
    } else {
      tree_position =
          tree_position->CreateChildPositionAt(tree_position->child_index_);
    }
    CHECK(!tree_position->IsNullPosition(), base::NotFatalUntil::M163);
  } while (!tree_position->IsLeaf());

  CHECK(tree_position->IsLeafTreePosition(), base::NotFatalUntil::M163);
  return tree_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsTextPosition() const {
  if (IsNullPosition() || IsTextPosition()) {
    return Clone();
  }

  AXPositionInstance copy = Clone();
  // Check if it is a "before text" position.
  if (copy->child_index_ == BEFORE_TEXT) {
    DCHECK(copy->IsLeaf())
        << "Before text positions can only appear on leaf nodes.";
    // If the current text offset is valid, we don't touch it to potentially
    // allow converting from a text position to a tree position and back
    // without losing information.
    //
    // We test for INVALID_OFFSET and greater than 0 first, due to the
    // possible performance cost of calling `MaxTextOffset()`. Also, if the
    // text offset is already 0, we don't need to touch it, and if it is less
    // than `MaxTextOffset()` we don't modify it as explained above.
    DCHECK_GE(copy->text_offset_, INVALID_OFFSET)
        << "Unrecognized text offset.";
    if (copy->text_offset_ == INVALID_OFFSET ||
        (copy->text_offset_ > 0 &&
         copy->text_offset_ >= copy->MaxTextOffset())) {
      copy->text_offset_ = 0;
    }

    copy->kind_ = AXPositionKind::TEXT_POSITION;
    return copy;
  }

  // Leaf nodes might have descendants that should be hidden for text
  // navigation purposes, thus we can't rely solely on `AnchorChildCount()`.
  // Any child index that is not `BEFORE_TEXT` should be treated as indicating
  // an "after text" position. (See `IsInEmptyObject()` for more information.)
  // ++kButton "<embedded_object_character>" (empty)
  // ++++kGenericContainer ignored (Might sometimes be added by Blink.)
  if (copy->IsLeaf() || copy->child_index_ == copy->AnchorChildCount()) {
    copy->text_offset_ = copy->MaxTextOffset();
    copy->kind_ = AXPositionKind::TEXT_POSITION;
    return copy;
  }

  CHECK_GE(copy->child_index_, 0, base::NotFatalUntil::M163);
  // TODO(crbug.com/584263468): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK_LT(copy->child_index_, copy->AnchorChildCount());
  int new_offset = 0;
  for (int i = 0; i <= child_index_; ++i) {
    AXPositionInstance child = copy->CreateChildPositionAt(i);
    // TODO(crbug.com/587546125): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK(!child->IsNullPosition());
    // If the current text offset is valid, we don't touch it to
    // potentially allow converting from a text position to a tree
    // position and back without losing information. Otherwise, if the
    // text_offset is invalid, equals to 0 or is smaller than
    // |new_offset|, we reset it to the beginning of the current child.
    if (i == child_index_ && copy->text_offset_ <= new_offset) {
      copy->text_offset_ = new_offset;
      break;
    }

    int child_length = child->MaxTextOffsetInParent();
    // Same comment as above: we don't touch the text offset if it's
    // already valid.
    if (i == child_index_ &&
        (copy->text_offset_ > (new_offset + child_length) ||
         // When the text offset is equal to the text's length but this is
         // not an "after text" position.
         (!copy->AtEndOfAnchor() &&
          copy->text_offset_ == (new_offset + child_length)))) {
      copy->text_offset_ = new_offset;
      break;
    }

    new_offset += child_length;
  }

  // Affinity should always be left as downstream. The only case when the
  // resulting text position is at the end of the line is when we get an
  // "after text" leaf position, but even in this case downstream is
  // appropriate because there is no ambiguity whether the position is at
  // the end of the current line vs. the start of the next line. It would
  // always be the former.
  copy->kind_ = AXPositionKind::TEXT_POSITION;
  return copy;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsLeafTextPosition() const {
  if (IsNullPosition() || IsLeaf()) {
    return AsTextPosition();
  }

  AXPositionInstance text_position = Clone();
  if (IsTreePosition()) {
    DCHECK_NE(child_index(), BEFORE_TEXT)
        << "Before text positions should only be present on leaf anchor "
           "nodes.";
    DCHECK_GT(AnchorChildCount(), 0)
        << "Non-leaf positions should be anchored to nodes that have "
           "children.";

    // We can't go directly to a text position if we are initially dealing
    // with a tree position, because empty child objects contribute no text to
    // the tree's text representation and thus the existing child index
    // information would be lost.
    //
    // ++kRootWebArea
    // ++++kGenericContainer (empty object)
    // ++++kGenericContainer (empty object)
    // TreePosition anchor=kRootWebArea child_index=1 would turn into a text
    // position on the same anchor but with a text offset of 0 if we call
    // `AsTextPosition()` immediately before first anchoring ourselves to the
    // selected child node.
    if (child_index() > 0 && child_index() == AnchorChildCount()) {
      text_position = CreateChildPositionAt(child_index() - 1)
                          ->CreatePositionAtEndOfAnchor();
    } else {
      text_position = CreateChildPositionAt(child_index());
    }
  }
  text_position = text_position->AsTextPosition();
  // TODO(crbug.com/584451866): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK(!text_position->IsNullPosition());

  int offset_in_parent = text_position->text_offset_;
  // Determine the anchor and text offset of the leaf equivalent position by
  // counting characters that are previous in tree order than
  // `offset_in_parent`.
  while (!text_position->IsLeaf()) {
    AXPositionInstance child = text_position->CreateChildPositionAt(0);
    CHECK(!child->IsNullPosition(), base::NotFatalUntil::M163);

    // Note that even though ignored children should not contribute any text
    // content or hypertext to the tree's text representation, we have to
    // include them because they might contain unignored descendants. We only
    // exclude them if they are both ignored and contain no text content or
    // hypertext. The latter is to avoid, as much as we can, the possibility
    // that an unignored position will turn into an ignored one after calling
    // this method.
    for (int i = 1;
         i < text_position->AnchorChildCount() && offset_in_parent >= 0; ++i) {
      const int child_length_in_parent = child->MaxTextOffsetInParent();
      const bool contributes_no_text_in_parent = (child_length_in_parent == 0);
      const bool is_anchor_unignored = !child->GetAnchor()->IsIgnored();
      if (offset_in_parent == 0 && contributes_no_text_in_parent &&
          is_anchor_unignored) {
        // If the text offset corresponds to multiple child positions because
        // some of the children have no text content or hypertext, the above
        // condition ensures that the first child will be chosen; unless it is
        // ignored as explained before.
        break;
      }

      if (offset_in_parent < child_length_in_parent) {
        break;
      }

      if (affinity_ == ax::mojom::TextAffinity::kUpstream &&
          offset_in_parent == child_length_in_parent) {
        // Maintain upstream affinity so that we'll be able to choose the
        // correct leaf anchor if the text offset is right on the boundary
        // between two leaves.
        child->affinity_ = ax::mojom::TextAffinity::kUpstream;
        break;
      }

      child = text_position->CreateChildPositionAt(i);
      offset_in_parent -= child_length_in_parent;
    }

    // The text offset provided by our parent position might need to be
    // adjusted, if this is an "after text" position and our anchor node is an
    // embedded object (as determined by `IsEmbeddedObjectInParent()`).
    // ++kRootWebArea "<embedded_object>"
    // ++++kParagraph "Hello"
    // TextPosition anchor=kRootWebArea text_offset=1
    // should be translated into the following text position
    // TextPosition anchor=kParagraph text_offset=5 annotated_text=Hello<>
    // and not into the following one
    // TextPosition anchor=kParagraph text_offset=1 annotated_text=<H>ello
    if (child->IsEmbeddedObjectInParent() &&
        offset_in_parent == child->MaxTextOffsetInParent()) {
      offset_in_parent -= child->MaxTextOffsetInParent();
      offset_in_parent += child->MaxTextOffset();
    }

    text_position = std::move(child);
  }

  CHECK(text_position->IsLeafTextPosition(), base::NotFatalUntil::M163);
  text_position->text_offset_ = offset_in_parent;
  // A leaf Text position is always downstream since there is no ambiguity as
  // to whether it refers to the end of the current or the start of the next
  // line.
  text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsDomSelectionPosition() const {
  if (IsNullPosition() || GetAnchor()->data().IsAtomicTextField()) {
    return Clone();
  }

  AXPositionInstance text_position = AsLeafTextPosition();
  if (text_position->GetAnchor() && text_position->GetAnchor()->GetRole() ==
                                        ax::mojom::Role::kInlineTextBox) {
    return text_position->CreateParentPosition();
  }
  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsUnignoredPosition(
    AXPositionAdjustmentBehavior adjustment_behavior) const {
  if (IsNullPosition() || !IsIgnored()) {
    return Clone();
  }

  AXPositionInstance leaf_tree_position = AsLeafTreePosition();

  // If this is a text position, first try moving up to a parent equivalent
  // position and check if the resulting position is still ignored. This
  // won't result in the loss of any information. We can't do that in the
  // case of tree positions, because we would be better off to move to the
  // next or previous position within the same anchor, as this would lose
  // less information than moving to a parent equivalent position.
  //
  // Text positions are considered ignored if either the current anchor is
  // ignored, or if the equivalent leaf tree position is ignored.
  // If this position is a leaf text position, or the equivalent leaf tree
  // position is ignored, then it's not possible to create an ancestor text
  // position that is unignored.
  if (IsTextPosition() && !IsLeafTextPosition() &&
      !leaf_tree_position->IsIgnored()) {
    AXPositionInstance unignored_position = CreateParentPosition();
    while (!unignored_position->IsNullPosition()) {
      // Since the equivalent leaf tree position is unignored, search for the
      // first unignored ancestor anchor and return that text position.
      if (!unignored_position->GetAnchor()->IsIgnored()) {
        // TODO(crbug.com/582551042): CHECK-exclusion: Convert to a CHECK once
        // we are confident it won't be triggered.
        DCHECK(!unignored_position->IsIgnored());
        return unignored_position;
      }
      unignored_position = unignored_position->CreateParentPosition();
    }
  }

  // There is a possibility that the position became unignored by moving to a
  // leaf equivalent position. Otherwise, we have no choice but to move to the
  // next or previous position and lose some information in the process.
  while (leaf_tree_position->IsIgnored()) {
    switch (adjustment_behavior) {
      case AXPositionAdjustmentBehavior::kMoveForward:
        leaf_tree_position = leaf_tree_position->CreateNextLeafTreePosition();
        break;
      case AXPositionAdjustmentBehavior::kMoveBackward:
        leaf_tree_position =
            leaf_tree_position->CreatePreviousLeafTreePosition();
        // in case the unignored leaf node contains some text, ensure that the
        // resulting position is an "after text" position, as such a position
        // would be the closest to the ignored one, given the fact that we are
        // moving backwards through the tree.
        leaf_tree_position = leaf_tree_position->CreatePositionAtEndOfAnchor();
        break;
    }
  }

  if (IsTextPosition()) {
    return leaf_tree_position->AsTextPosition();
  }
  return leaf_tree_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsUnignoredSelectionPosition(
    AXPositionAdjustmentBehavior adjustment_behavior,
    bool force_convert_leaf_to_text) const {
  if (IsNullPosition() || !IsIgnored()) {
    return Clone();
  }

  AXPositionInstance position =
      AsValidPosition()->AsUnignoredPosition(adjustment_behavior);

  // Moving to an unignored position might have placed the position on a leaf
  // node. Any selection endpoint that is inside a leaf node is expressed as a
  // text position in AXTreeData. (Note that in this context "leaf node" means
  // a node with no children or with only ignored children. This does not
  // refer to a platform leaf.)
  if (force_convert_leaf_to_text && position->IsLeafTreePosition()) {
    position = position->AsTextPosition();
  }

  // We do not expect the selection to have an endpoint on an inline text
  // box as this will create issues with parts of the code that don't use
  // inline text boxes.
  if (position->IsTextPosition() &&
      position->GetRole() == ax::mojom::Role::kInlineTextBox) {
    position = position->CreateParentPosition();
  }

  return position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::TryAsUnignoredPositionPreservingAnchor(
    AXPositionAdjustmentBehavior behavior) const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance new_position = AsUnignoredPosition(behavior);
  if (GetAnchor() == new_position->GetAnchor()) {
    return new_position;
  }

  // AsUnignoredPosition() may return a position that is anchored at a
  // different node: an unignored ancestor, a descendant leaf, or the nearest
  // unignored leaf in the requested direction, possibly outside this
  // position's subtree. In such case, we need to create a new position that
  // is anchored at the same node as this position. To do this, check to see
  // if it can be expressed in terms of the original anchor.
  const ax::mojom::MoveDirection move_direction =
      behavior == AXPositionAdjustmentBehavior::kMoveForward
          ? ax::mojom::MoveDirection::kForward
          : ax::mojom::MoveDirection::kBackward;
  new_position =
      new_position->CreateAncestorPosition(GetAnchor(), move_direction);
  if (new_position->IsNullPosition()) {
    // The position found is outside the original anchor's subtree. Instead,
    // start from the anchor boundary in the requested direction and call
    // AsUnignoredPosition() in the opposite direction.
    switch (behavior) {
      case AXPositionAdjustmentBehavior::kMoveBackward:
        new_position = CreatePositionAtStartOfAnchor()->AsUnignoredPosition(
            AXPositionAdjustmentBehavior::kMoveForward);
        break;
      case AXPositionAdjustmentBehavior::kMoveForward:
        new_position = CreatePositionAtEndOfAnchor()->AsUnignoredPosition(
            AXPositionAdjustmentBehavior::kMoveBackward);
        break;
    }
    new_position =
        new_position->CreateAncestorPosition(GetAnchor(), move_direction);
  }
  // `new_position` is now either rooted at the original anchor or null. If it
  // is still ignored, return the original position, or null if the anchor
  // itself is ignored. Return null also if `new_position` is null.
  if (new_position->IsIgnored()) {
    if (!GetAnchor()->IsIgnored()) {
      return Clone();
    }
    return CreateNullPosition();
  }

  // Retain original position type.
  if (IsTextPosition()) {
    new_position = new_position->AsTextPosition();
  } else {
    new_position = new_position->AsTreePosition();
  }
  return new_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXRangeType
AXPosition<AXPositionType, AXNodeType>::ExpandToEnclosingTextBoundary(
    ax::mojom::TextBoundary boundary,
    AXRangeExpandBehavior expand_behavior) const {
  AXMovementOptions left_options{AXBoundaryBehavior::kStopAtAnchorBoundary,
                                 AXBoundaryDetection::kCheckInitialPosition};
  AXMovementOptions right_options{
      AXBoundaryBehavior::kStopAtAnchorBoundary,
      AXBoundaryDetection::kDontCheckInitialPosition};
  if (boundary == ax::mojom::TextBoundary::kWebPage) {
    left_options =
        right_options = {AXBoundaryBehavior::kCrossBoundary,
                         AXBoundaryDetection::kDontCheckInitialPosition};
  }

  switch (expand_behavior) {
    case AXRangeExpandBehavior::kLeftFirst: {
      AXPositionInstance left_position = CreatePositionAtTextBoundary(
          boundary, ax::mojom::MoveDirection::kBackward, left_options);
      AXPositionInstance right_position =
          left_position->CreatePositionAtTextBoundary(
              boundary, ax::mojom::MoveDirection::kForward, right_options);
      return AXRangeType(std::move(left_position), std::move(right_position));
    }
    case AXRangeExpandBehavior::kRightFirst: {
      AXPositionInstance right_position = CreatePositionAtTextBoundary(
          boundary, ax::mojom::MoveDirection::kForward, left_options);
      AXPositionInstance left_position =
          right_position->CreatePositionAtTextBoundary(
              boundary, ax::mojom::MoveDirection::kBackward, right_options);
      return AXRangeType(std::move(left_position), std::move(right_position));
    }
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtTextBoundary(
    ax::mojom::TextBoundary boundary,
    ax::mojom::MoveDirection direction,
    AXMovementOptions options) const {
  AXPositionInstance resulting_position = CreateNullPosition();
  switch (boundary) {
    case ax::mojom::TextBoundary::kNone:
      NOTREACHED();

    case ax::mojom::TextBoundary::kCharacter:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousCharacterPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextCharacterPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kFormatEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousFormatEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextFormatEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kFormatStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousFormatStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextFormatStartPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kFormatStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousFormatStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextFormatEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kLineEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousLineEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextLineEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kLineStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousLineStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextLineStartPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kLineStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousLineStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextLineEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kObject:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePositionAtStartOfAnchor();
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreatePositionAtEndOfAnchor();
          break;
      }
      break;

    case ax::mojom::TextBoundary::kPageEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousPageEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextPageEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kPageStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousPageStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextPageStartPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kPageStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousPageStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextPageEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kParagraphEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousParagraphEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextParagraphEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kParagraphStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousParagraphStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextParagraphStartPosition(options);
          break;
      }
      break;

    // For UI Automation, empty lines after a paragraph should be merged into
    // the preceding paragraph.
    //
    // See
    // https://docs.microsoft.com/en-us/windows/win32/winauto/uiauto-uiautomationtextunits#paragraph
    case ax::mojom::TextBoundary::kParagraphStartSkippingEmptyParagraphs:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position =
              CreatePreviousParagraphStartPositionSkippingEmptyParagraphs(
                  options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position =
              CreateNextParagraphStartPositionSkippingEmptyParagraphs(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kParagraphStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousParagraphStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextParagraphEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kSentenceEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousSentenceEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextSentenceEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kSentenceStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousSentenceStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextSentenceStartPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kSentenceStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousSentenceStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextSentenceEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kWebPage:
      DCHECK_EQ(options.boundary_behavior, AXBoundaryBehavior::kCrossBoundary)
          << "We can't reach the start of the whole contents if we are "
             "disallowed from crossing boundaries.";
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePositionAtStartOfContent();
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreatePositionAtEndOfContent();
          break;
      }
      break;

    case ax::mojom::TextBoundary::kWordEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousWordEndPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextWordEndPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kWordStart:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousWordStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextWordStartPosition(options);
          break;
      }
      break;

    case ax::mojom::TextBoundary::kWordStartOrEnd:
      switch (direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          resulting_position = CreatePreviousWordStartPosition(options);
          break;
        case ax::mojom::MoveDirection::kForward:
          resulting_position = CreateNextWordEndPosition(options);
          break;
      }
      break;
  }

  return resulting_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtStartOfAnchor() const {
  const AXNode* anchor = GetAnchor();
  if (!anchor) {
    return CreateNullPosition();
  }

  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return CreateNullPosition();
    case AXPositionKind::TREE_POSITION:
      return CreateTreePositionAtStartOfAnchor(*anchor);
    case AXPositionKind::TEXT_POSITION:
      return CreateTextPosition(*anchor, 0 /* text_offset */,
                                ax::mojom::TextAffinity::kDownstream);
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtEndOfAnchor() const {
  const AXNode* anchor = GetAnchor();
  if (!anchor) {
    return CreateNullPosition();
  }

  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      return CreateNullPosition();
    case AXPositionKind::TREE_POSITION:
      return CreateTreePositionAtEndOfAnchor(*anchor);
    case AXPositionKind::TEXT_POSITION:
      return CreateTextPosition(*anchor, MaxTextOffset(),
                                ax::mojom::TextAffinity::kDownstream);
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtStartOfAXTree() const {
  AXPositionInstance root_position =
      AsTreePosition()
          ->CreateAXTreeRootAncestorPosition(
              ax::mojom::MoveDirection::kBackward)
          ->CreatePositionAtStartOfAnchor();
  if (IsTextPosition()) {
    root_position = root_position->AsTextPosition();
  }
  DCHECK_EQ(root_position->tree_id_, tree_id_)
      << "`CreatePositionAtStartOfAXTree` should not cross any tree "
         "boundaries, neither return the null position.";
  return root_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtEndOfAXTree() const {
  AXPositionInstance root_position =
      AsTreePosition()->CreateAXTreeRootAncestorPosition(
          ax::mojom::MoveDirection::kBackward);
  AXPositionInstance last_position =
      root_position->CreatePositionAtEndOfAnchor()->AsLeafTreePosition();
  if (IsTextPosition()) {
    last_position = last_position->AsTextPosition();
  }
  return last_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtStartOfContent() const {
  AXPositionInstance root_position =
      AsTreePosition()
          ->CreateRootAncestorPosition(ax::mojom::MoveDirection::kBackward)
          ->CreatePositionAtStartOfAnchor();
  if (IsTextPosition()) {
    root_position = root_position->AsTextPosition();
  }
  return root_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtEndOfContent() const {
  AXPositionInstance root_position =
      AsTreePosition()->CreateRootAncestorPosition(
          ax::mojom::MoveDirection::kBackward);
  AXPositionInstance last_position =
      root_position->CreatePositionAtEndOfAnchor()->AsLeafTreePosition();
  if (IsTextPosition()) {
    last_position = last_position->AsTextPosition();
  }
  return last_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateChildPositionAt(
    int child_index) const {
  if (IsNullPosition() || IsLeaf()) {
    return CreateNullPosition();
  }

  if (child_index < 0 || child_index >= AnchorChildCount()) {
    return CreateNullPosition();
  }

  const AXNode* child_anchor =
      GetAnchor()->GetChildAtIndexCrossingTreeBoundary(child_index);
  if (!child_anchor) {
    return CreateNullPosition();
  }

  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      NOTREACHED();
    case AXPositionKind::TREE_POSITION:
      return CreateTreePositionAtStartOfAnchor(*child_anchor);
    case AXPositionKind::TEXT_POSITION:
      return CreateTextPosition(*child_anchor, 0 /* text_offset */,
                                ax::mojom::TextAffinity::kDownstream);
  }

  return CreateNullPosition();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateParentPosition(
    ax::mojom::MoveDirection move_direction) const {
  if (IsNullPosition()) {
    return CreateNullPosition();
  }

  const AXNode* parent_anchor = GetAnchor()->GetParentCrossingTreeBoundary();
  if (!parent_anchor) {
    return CreateNullPosition();
  }

  const AXTree* tree = parent_anchor->tree();
  CHECK(tree, base::NotFatalUntil::M163);

  switch (kind_) {
    case AXPositionKind::NULL_POSITION:
      NOTREACHED();

    case AXPositionKind::TREE_POSITION: {
      if (IsLeafNodeForTreePosition(*parent_anchor)) {
        if (AtEndOfAnchor() ||
            move_direction == ax::mojom::MoveDirection::kForward) {
          // If this position is an "after children" or an "after text"
          // position inside of a leaf, or we are seeking a parent position
          // for a forward movement operation with a parent leaf anchor,
          // return a position at the end of the parent anchor.
          return CreateTreePositionAtEndOfAnchor(*parent_anchor);
        }
        // If we are seeking a parent position for a backward movement
        // operation, return a position at the start of the parent anchor.
        return CreateTreePositionAtStartOfAnchor(*parent_anchor);
      }

      // If this position is an "after children" or an "after text" position,
      // return either an "after children" position on the parent anchor, or a
      // position anchored at the next child, depending on whether this is the
      // last child in its parent anchor.
      int child_index = AnchorIndexInParent();
      if (AtEndOfAnchor()) {
        return CreateTreePosition(*parent_anchor, (child_index + 1));
      }

      switch (move_direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          // "move_direction" is only important when this position is an
          // "embedded object in parent", i.e., when this position's anchor is
          // represented by an "object replacement character" in the text of
          // its parent anchor. In this case we need to keep the child index
          // to be right before the "object replacement character". If this is
          // not an "embedded object in parent", then we simply need to use
          // the "AnchorIndexInParent" for the child index. However, since
          // "AnchorIndexInParent" always returns a child index that is before
          // any "object replacement character" in our parent, we use that for
          // both situations.
          return CreateTreePosition(*parent_anchor, child_index);
        case ax::mojom::MoveDirection::kForward:
          // "move_direction" is only important when this position is an
          // "embedded object in parent", i.e., when this position's anchor is
          // represented by an "object replacement character" in the text of
          // its parent anchor. In this case we need to move the child index
          // to be after the "object replacement character" when this position
          // is not at the start of its anchor. If this is not an "embedded
          // object in parent", then we simply need to use the
          // "AnchorIndexInParent" for the child index.
          if (!AtStartOfAnchor() && IsEmbeddedObjectInParent()) {
            ++child_index;
          }
          return CreateTreePosition(*parent_anchor, child_index);
      }
    }

    case AXPositionKind::TEXT_POSITION: {
      // On some platforms, such as Android, Mac and Chrome OS, the text
      // content of a node is made up by concatenating the text of child
      // nodes. On other platforms, such as Windows IAccessible2 and Linux
      // ATK, child nodes are represented by a single "object replacement
      // character".
      //
      // If our parent's text content is a concatenation of all its children's
      // text, we need to maintain the affinity and compute the corresponding
      // text offset. Otherwise, we have no choice but to return a position
      // that is either before or after this child, losing some information in
      // the process. Regardless to whether our parent contains all our text,
      // we always recompute the affinity when the position is after the
      // child.
      //
      // Recomputing the affinity in the latter situation is important because
      // even though a text position might unambiguously be at the end of a
      // line, its parent position might be the same as the parent position of
      // a position that represents the start of the next line. For example:
      //
      // staticText name='Line oneLine two'
      // ++inlineTextBox name='Line one'
      // ++inlineTextBox name='Line two'
      //
      // If the original position is at the end of the inline text box for
      // "Line one", then the resulting parent equivalent position would be
      // the same as the one that would have been computed if the original
      // position were at the start of the inline text box for "Line two".

      const int max_text_offset = MaxTextOffset();

      // TODO(crbug.com/40885940): temporary disabled until ax position
      // autocorrection issue is fixed.
      // DCHECK_LE(text_offset_, max_text_offset);

      const int max_text_offset_in_parent =
          IsEmbeddedObjectInParent()
              ? AXNode::kEmbeddedObjectCharacterLengthUTF16
              : max_text_offset;
      int parent_offset = AnchorTextOffsetInParent();
      ax::mojom::TextAffinity parent_affinity = affinity_;

      // "max_text_offset > 0" is required to filter out anchor nodes that are
      // either ignored or empty, i.e. those that contribute no text content
      // or hypertext to their parent's text representation. (See example in
      // the "else" block.)
      if (max_text_offset > 0 && max_text_offset == max_text_offset_in_parent) {
        // Our parent contains all our text. No information would be lost when
        // moving to a parent equivalent position. It turns out, that even in
        // the unusual case where there is a single character in our anchor's
        // text content but our anchor is represented in our parent by an
        // "embedded object replacement character" and not by our text
        // content, the outcome is still correct.
        parent_offset += text_offset_;
      } else {
        // Our parent represents our anchor node using an "object replacement"
        // character in its text representation. Or, our anchor is a text node
        // that is ignored or empty, and so contributes no text in its
        // parent's text representation. For example:
        // ++kTextField "Before after."
        // ++++kStaticText "Before "
        // ++++kStaticText "Ignored text" ignored
        // ++++kStaticText "after."
        // TextPosition anchor=kStaticText (ignored) text_offset=2
        // annotated_text="Ig<n>ored text"

        if (text_offset_ > 0 && text_offset_ < max_text_offset) {
          // If this is a "before text" or an "after text" position, i.e. if
          // "text_offset_" == 0 or "max_text_offset", then the child position
          // is clearly before or clearly after any "object replacement
          // character". No information would be lost when moving to a parent
          // equivalent position, including affinity which can easily be
          // computed. Otherwise, we should decide whether to set the parent
          // position to be before or after the child, based on the direction
          // of motion, and also reset the affinity.
          switch (move_direction) {
            case ax::mojom::MoveDirection::kNone:
              NOTREACHED();
            case ax::mojom::MoveDirection::kBackward:
              // Keep the offset to be right before the embedded object
              // character.
              break;
            case ax::mojom::MoveDirection::kForward:
              // Set the offset to be after the embedded object character.
              parent_offset += max_text_offset_in_parent;
              break;
          }
        } else if (text_offset_ == max_text_offset) {
          // Clearly, this is an "after text" position. The text offset should
          // be after the "object replacement character". No information would
          // be lost when moving to a parent equivalent position, including
          // affinity which can easily be computed.
          parent_offset += max_text_offset_in_parent;
        }

        // The original affinity doesn't apply any more. In most cases, it
        // should be downstream, unless there is an ambiguity as to whether
        // the parent position is between the end of one line and the start of
        // the next. We perform this check below.
        parent_affinity = ax::mojom::TextAffinity::kDownstream;
      }

      // There are two cases for which we need to set an upstream affinity on
      // the parent position:
      //
      // Case 1:
      // If the current position is pointing at the end of its anchor, we need
      // to check if the parent position has introduced ambiguity as to
      // whether it refers to the end of a line or the start of the next.
      // Ambiguity is only present when the parent position points to a text
      // offset that is neither at the start nor at the end of its anchor. We
      // check for ambiguity by creating the parent position and testing if it
      // is erroneously at the start of the next line. Given that the current
      // position, by the nature of being at the end of its anchor, could only
      // be at end of line, the fact that the parent position is also
      // determined to be at start of line demonstrates the presence of
      // ambiguity which is resolved by setting its affinity to upstream.
      //
      // We could not have checked if the child was at the end of the line,
      // because our "AtEndOfLine" predicate takes into account trailing line
      // breaks, which would create false positives.
      //
      // Case 2:
      // If the current position is followed by a generated newline character,
      // which is a character that is actually not represented in the text
      // content of the nodes but should still act as a stop when navigating
      // to the previous/next character.
      //
      // When this is the case, we almost always want to set an upstream
      // affinity on the `parent_position`. The only exception is when our
      // current position is contained on a descendant of an empty object,
      // because an empty object will hide the textual representation of its
      // descendants, including the generated newline characters, by exposing
      // a only the empty object character.
      //
      // Example:
      // ++1 kLink "<embedded_object>"
      // ++++2 kStaticText "hello" IsLineBreakingObject=true
      // ++++++3 kInlineTextBox "hello"
      // ++++4 kStaticText "world"
      // ++++++5 kInlineTextBox "world"
      //
      // While there should be a generated newline character at the end of a
      // position created on node 2, there won't be one represented to the
      // user because node 1 simply exposes the empty object character and not
      // its children's text.

      AXPositionInstance parent_position =
          CreateTextPosition(*parent_anchor, parent_offset, parent_affinity);
      if ((AtEndOfAnchor() && !parent_position->AtStartOfAnchor() &&
           !parent_position->AtEndOfAnchor() &&
           parent_position->AtStartOfLine()) ||
          (!IsEmbeddedObjectInParent() && IsFollowedByGeneratedNewline())) {
        parent_position->affinity_ = ax::mojom::TextAffinity::kUpstream;
      }
      return parent_position;
    }
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLeafTreePosition() const {
  return CreateNextLeafTreePosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLeafTreePosition() const {
  return CreatePreviousLeafTreePosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLeafTextPosition() const {
  return CreateNextLeafTextPosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLeafTextPosition() const {
  return CreatePreviousLeafTextPosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextPositionAtAnchorWithText()
    const {
  AXPositionInstance text_position = AsLeafTextPosition();
  do {
    text_position = text_position->CreateNextLeafTextPosition(
        base::BindRepeating(&AbortMoveAtRootBoundary));
  } while (!text_position->IsNullPosition() &&
           (text_position->IsIgnored() || !text_position->MaxTextOffset()));

  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousPositionAtAnchorWithText()
    const {
  AXPositionInstance text_position = AsLeafTextPosition();
  do {
    text_position = text_position->CreatePreviousLeafTextPosition(
        base::BindRepeating(&AbortMoveAtRootBoundary));
  } while (!text_position->IsNullPosition() &&
           (text_position->IsIgnored() || !text_position->MaxTextOffset()));

  return text_position->CreatePositionAtEndOfAnchor();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextNonLineBreakPosition() const {
  AXPositionInstance position = Clone();
  while (!position->IsNullPosition() && position->GetAnchor()->IsLineBreak()) {
    position = position->CreateNextPositionAtAnchorWithText();
  }
  return position;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType,
                AXNodeType>::AllowsCharacterStopsOnGeneratedNewline() const {
  return g_ax_embedded_object_behavior ==
             AXEmbeddedObjectBehavior::kExposeCharacterForHypertext ||
         g_ax_embedded_object_behavior ==
             AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent ||
         !IsInUnignoredEmptyObject();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsFollowedByGeneratedNewline()
    const {
  AXPositionInstance leaf_text_position = AsLeafTextPosition();
  if (!leaf_text_position->AllowsCharacterStopsOnGeneratedNewline() ||
      leaf_text_position->affinity_ != ax::mojom::TextAffinity::kDownstream ||
      !leaf_text_position->AtEndOfParagraph()) {
    return false;
  }

  // Line break nodes (e.g., <br>) have their own newline character and
  // never report a generated newline.
  if (leaf_text_position->GetAnchor()->IsLineBreak()) {
    return false;
  }

  AXPositionInstance next_position =
      leaf_text_position->CreateNextPositionAtAnchorWithText();
  if (next_position->IsNullPosition()) {
    return false;
  }

  // If the next text anchor is a line break (e.g., <br>), check whether
  // the <br> sits between two different block-level containers. If so,
  // report the generated paragraph boundary newline HERE (at the end of
  // the current non-br text, before the <br>), so it appears as a
  // separate character BEFORE the <br>'s own newline during traversal.
  if (next_position->GetAnchor()->IsLineBreak()) {
    // Line breaks inside atomic text fields (e.g., <textarea>) are always
    // internal line breaks, not paragraph boundaries. No generated
    // paragraph-boundary newline should be produced.
    if (next_position->GetAnchor()->IsDescendantOfAtomicTextField()) {
      return false;
    }

    // Walk past all consecutive <br> elements to find the next non-br
    // text anchor.
    AXPositionInstance past_brs =
        next_position->CreateNextNonLineBreakPosition();
    if (past_brs->IsNullPosition() ||
        !past_brs->AllowsCharacterStopsOnGeneratedNewline()) {
      return false;
    }

    // Find paragraph containers (nearest non-<br> line-breaking ancestor)
    // for the current text, the <br>, and the text after the <br>s.
    const AXNode* current_container =
        leaf_text_position->GetAnchor()->GetParagraphContainerAncestor();
    const AXNode* next_container =
        past_brs->GetAnchor()->GetParagraphContainerAncestor();
    const AXNode* br_container =
        next_position->GetAnchor()->GetParagraphContainerAncestor();

    const bool containers_changed = current_container && next_container &&
                                    current_container != next_container;
    // Only report a generated newline if the <br> is truly between two
    // different block containers AND its paragraph container is an
    // ancestor of both. If the br is in its own sibling block container
    // (e.g., <p>A</p><div><br></div><p>B</p>), it's not truly
    // "between" the blocks — it's inside its own block.
    const bool br_is_between_containers =
        br_container && current_container && next_container &&
        br_container != current_container && br_container != next_container &&
        current_container->IsDescendantOf(br_container) &&
        next_container->IsDescendantOf(br_container);

    return containers_changed && br_is_between_containers;
  }

  if (!next_position->AllowsCharacterStopsOnGeneratedNewline()) {
    return false;
  }

  // When no line breaks are involved, generate a newline at any paragraph
  // boundary.
  return next_position->AtStartOfParagraph();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsPrecededByGeneratedNewline()
    const {
  // Generated newlines are virtual characters representing paragraph
  // boundaries. When <br> elements sit between block-level containers
  // (e.g., <div>A</div><br><div>B</div>), the generated newline is
  // located at the end of the text BEFORE the <br>. Therefore:
  //   - The first <br> position IS preceded by a generated newline (it's
  //     right before the <br>)
  //   - Non-<br> positions after a <br> sequence are NOT preceded by a
  //     generated newline (the generated newline is before the <br>,
  //     separated by the <br>'s own newline character)
  AXPositionInstance leaf_text_position = AsLeafTextPosition();
  if (!leaf_text_position->AllowsCharacterStopsOnGeneratedNewline() ||
      !leaf_text_position->AtStartOfParagraph()) {
    return false;
  }

  AXPositionInstance previous_position =
      leaf_text_position->CreatePreviousPositionAtAnchorWithText();
  if (previous_position->IsNullPosition()) {
    // When it's null, it's because we've reached the beginning of the tree.
    // We need to make sure we didn't skip any generated newlines that could
    // have been before the start of the page and our current position.
    AXPositionInstance start_of_content =
        CreatePositionAtStartOfContent()->AsLeafTextPosition();
    return *start_of_content < *this &&
           start_of_content->IsFollowedByGeneratedNewline();
  }

  if (previous_position->GetAnchor()->IsLineBreak()) {
    return false;
  }

  // Any generated newline before this position follows the previous text.
  return previous_position->IsFollowedByGeneratedNewline();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsLeafTextPositionBeforeCharacter()
    const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance leaf_text_position = AsLeafTextPosition();
  if (leaf_text_position->IsFollowedByGeneratedNewline()) {
    return leaf_text_position;
  }

  AXPositionInstance text_position = AsTextPosition();

  // In case the input affinity is upstream, reset it to downstream.
  //
  // This is to ensure that when we find the equivalent leaf text position, it
  // will be at the start of anchor if the original position is anchored to a
  // node higher up in the tree and pointing to a text offset that falls on
  // the boundary between two leaf nodes. In other words, the returned
  // position will always be "before character".
  text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
  text_position = text_position->AsLeafTextPosition();
  DCHECK(!text_position->IsNullPosition())
      << "Adjusting to a leaf position should never turn a non-null position "
         "into a null one.";

  if (!text_position->IsIgnored() && !text_position->AtEndOfAnchor()) {
    std::unique_ptr<base::i18n::BreakIterator> grapheme_iterator =
        text_position->GetGraphemeIterator();
    // The following situation should not be possible but there are existing
    // crashes in the field.
    //
    // TODO(nektar): Remove this workaround as soon as the source of the bug
    // is identified.
    if (text_position->text_offset_ < 0 ||
        text_position->text_offset_ > text_position->MaxTextOffset()) {
      SANITIZER_NOTREACHED() << "Offset range error:\n" << ToDebugString();
      return CreateNullPosition();
    }
    CHECK_GE(text_position->text_offset_, 0, base::NotFatalUntil::M163);
    CHECK_LE(text_position->text_offset_, text_position->MaxTextOffset(),
             base::NotFatalUntil::M163);
    while (!text_position->AtStartOfAnchor() &&
           (!gfx::IsValidCodePointIndex(
                text_position->GetText(),
                static_cast<size_t>(text_position->text_offset_)) ||
            (grapheme_iterator &&
             !grapheme_iterator->IsGraphemeBoundary(
                 static_cast<size_t>(text_position->text_offset_))))) {
      --text_position->text_offset_;
    }
    return text_position;
  }

  return text_position->CreateNextPositionAtAnchorWithText();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::AsLeafTextPositionAfterCharacter()
    const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance leaf_text_position = AsLeafTextPosition();
  if (leaf_text_position->IsPrecededByGeneratedNewline()) {
    return leaf_text_position;
  }

  AXPositionInstance text_position = AsTextPosition();
  // Temporarily set the affinity to upstream.
  //
  // This is to ensure that when we find the equivalent leaf text position, it
  // will be at the end of anchor if the original position is anchored to a
  // node higher up in the tree and pointing to a text offset that falls on
  // the boundary between two leaf nodes. In other words, the returned
  // position will always be "after character".
  text_position->affinity_ = ax::mojom::TextAffinity::kUpstream;
  text_position = text_position->AsLeafTextPosition();
  DCHECK(!text_position->IsNullPosition())
      << "Adjusting to a leaf position should never turn a non-null position "
         "into a null one.";

  if (!text_position->IsIgnored() && !text_position->AtStartOfAnchor()) {
    std::unique_ptr<base::i18n::BreakIterator> grapheme_iterator =
        text_position->GetGraphemeIterator();
    // The following situation should not be possible but there are existing
    // crashes in the field.
    //
    // TODO(nektar): Remove this workaround as soon as the source of the bug
    // is identified.
    if (text_position->text_offset_ < 0 ||
        text_position->text_offset_ > text_position->MaxTextOffset()) {
      SANITIZER_NOTREACHED() << "Offset range error:\n" << ToDebugString();
      return CreateNullPosition();
    }
    CHECK_GE(text_position->text_offset_, 0, base::NotFatalUntil::M163);
    CHECK_LE(text_position->text_offset_, text_position->MaxTextOffset(),
             base::NotFatalUntil::M163);
    while (!text_position->AtEndOfAnchor() &&
           (!gfx::IsValidCodePointIndex(
                text_position->GetText(),
                static_cast<size_t>(text_position->text_offset_)) ||
            (grapheme_iterator &&
             !grapheme_iterator->IsGraphemeBoundary(
                 static_cast<size_t>(text_position->text_offset_))))) {
      ++text_position->text_offset_;
    }

    // Reset the affinity to downstream, because an upstream affinity doesn't
    // make sense on a leaf anchor.
    text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
    return text_position;
  }

  return text_position->CreatePreviousPositionAtAnchorWithText();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextCharacterPosition(
    AXMovementOptions options) const {
  if (options.boundary_behavior == AXBoundaryBehavior::kStopAtAnchorBoundary &&
      AtEndOfAnchor()) {
    return Clone();
  }

  AXPositionInstance text_position = AsLeafTextPositionBeforeCharacter();
  if (text_position->IsNullPosition()) {
    if (options.boundary_behavior != AXBoundaryBehavior::kCrossBoundary) {
      text_position = Clone();
    }

    return text_position;
  }

  if (text_position->IsFollowedByGeneratedNewline()) {
    // If kStopAtAnchorBoundary is not set, simply return the next character
    // position, which is the start of the next anchor with text and might
    // potentially be on another node.
    if (options.boundary_behavior !=
        AXBoundaryBehavior::kStopAtAnchorBoundary) {
      return CreateNextPositionAtAnchorWithText();
    }
    // With kStopAtAnchorBoundary and kCheckInitialPosition, keep this
    // position, which is already at a character boundary before the newline.
    if (IsTextPosition() && options.boundary_detection ==
                                AXBoundaryDetection::kCheckInitialPosition) {
      return Clone();
    }
    // Otherwise, follow the same steps as for any other character boundary so
    // that the result stays on this position's anchor.
    text_position = CreateNextPositionAtAnchorWithText();
  } else {
    // Calling "AsLeafTextPositionBeforeCharacter" should have created a text
    // position that is either at a grapheme boundary, or a null position. If
    // our text offset is pointing to a position that is in the middle of a
    // grapheme cluster, we should not erroneously assume that we are at a
    // character boundary and stop because we had been asked to "stop if
    // already at boundary". However, we should not modify our position if
    // `AsLeafTextPositionBeforeCharacter` has simply moved us to the start of
    // the next leaf anchor because we originally happened to be at the end of
    // our current anchor. We also need to ensure that we are comparing two
    // positions that have the same affinity, since
    // `AsLeafTextPositionBeforeCharacter` resets the affinity to downstream,
    // while the original affinity might have been upstream.
    if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtAnchorBoundary &&
        options.boundary_detection ==
            AXBoundaryDetection::kCheckInitialPosition &&
        (AtEndOfAnchor() ||
         (IsTextPosition() &&
          *text_position == *CloneWithDownstreamAffinity()))) {
      return Clone();
    }

    int max_text_offset = text_position->MaxTextOffset();
    CHECK_LT(text_position->text_offset_, max_text_offset,
             base::NotFatalUntil::M163);
    std::unique_ptr<base::i18n::BreakIterator> grapheme_iterator =
        text_position->GetGraphemeIterator();
    do {
      ++text_position->text_offset_;
    } while (text_position->text_offset_ < max_text_offset &&
             grapheme_iterator &&
             !grapheme_iterator->IsGraphemeBoundary(
                 static_cast<size_t>(text_position->text_offset_)));
    CHECK_GT(text_position->text_offset_, 0, base::NotFatalUntil::M163);
    CHECK_LE(text_position->text_offset_, text_position->MaxTextOffset(),
             base::NotFatalUntil::M163);
  }

  // If the character boundary is in the same subtree, return a position
  // rooted at this position's anchor. This is necessary because we don't want
  // to return a position that might be in the shadow DOM when this position
  // is not.
  const AXNode* common_anchor = text_position->LowestCommonAnchor(*this);
  if (GetAnchor() == common_anchor) {
    text_position = text_position->CreateAncestorPosition(
        common_anchor, ax::mojom::MoveDirection::kForward);
  } else if (options.boundary_behavior ==
             AXBoundaryBehavior::kStopAtAnchorBoundary) {
    // If the next character position crosses the current anchor boundary
    // with kStopAtAnchorBoundary, snap to the end of the current anchor.
    return CreatePositionAtEndOfAnchor();
  }

  // Even if the resulting position is right on a soft line break, affinity is
  // defaulted to downstream so that this method will always produce the same
  // result regardless of the direction of motion or the input affinity.
  text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;

  if (IsTreePosition()) {
    return text_position->AsTreePosition();
  }
  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousCharacterPosition(
    AXMovementOptions options) const {
  if (options.boundary_behavior == AXBoundaryBehavior::kStopAtAnchorBoundary &&
      AtStartOfAnchor()) {
    return Clone();
  }

  AXPositionInstance text_position = AsLeafTextPositionAfterCharacter();
  if (text_position->IsNullPosition()) {
    if (options.boundary_behavior != AXBoundaryBehavior::kCrossBoundary) {
      text_position = Clone();
    }

    return text_position;
  }

  // Calling "AsLeafTextPositionAfterCharacter" should have created a text
  // position that is either at the start of an anchor that is preceded by a
  // generated newline, at a grapheme boundary or a null position.
  if (text_position->IsPrecededByGeneratedNewline()) {
    // With kStopAtAnchorBoundary and kCheckInitialPosition, keep this
    // position, which is already at a character boundary after the newline.
    if (IsTextPosition() &&
        options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtAnchorBoundary &&
        options.boundary_detection ==
            AXBoundaryDetection::kCheckInitialPosition) {
      return Clone();
    }
    // When `text_position` is right after a generated newline, the preceding
    // character boundary is at the end of the previous anchor with text or,
    // if there isn't one before the newline, at the start of content.
    AXPositionInstance previous_position =
        CreatePreviousPositionAtAnchorWithText();
    if (previous_position->IsNullPosition()) {
      previous_position =
          text_position->CreatePositionAtStartOfContent()->AsLeafTextPosition();
    }
    text_position = std::move(previous_position);
  } else {
    // If our text offset is pointing to a position that is in the middle of a
    // grapheme cluster, we should not erroneously assume that we are at a
    // character boundary and stop because we had been asked to "stop if
    // already at boundary". However, we should not modify our position if
    // `AsLeafTextPositionAfterCharacter` has simply moved us to the end of
    // the previous leaf anchor because we originally happened to be at the
    // start of our current anchor. We also need to ignore any differences
    // that might be due to the affinity, because that should not be a
    // determining factor as to whether we would stop if we are already at
    // boundary or not.
    if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtAnchorBoundary &&
        options.boundary_detection ==
            AXBoundaryDetection::kCheckInitialPosition &&
        (AtStartOfAnchor() ||
         (IsTextPosition() &&
          (*text_position == *CloneWithUpstreamAffinity() ||
           *text_position == *CloneWithDownstreamAffinity())))) {
      return Clone();
    }

    CHECK_GT(text_position->text_offset_, 0, base::NotFatalUntil::M163);
    std::unique_ptr<base::i18n::BreakIterator> grapheme_iterator =
        text_position->GetGraphemeIterator();
    do {
      --text_position->text_offset_;
    } while (!text_position->AtStartOfAnchor() && grapheme_iterator &&
             !grapheme_iterator->IsGraphemeBoundary(
                 static_cast<size_t>(text_position->text_offset_)));
    CHECK_GE(text_position->text_offset_, 0, base::NotFatalUntil::M163);
    CHECK_LT(text_position->text_offset_, text_position->MaxTextOffset(),
             base::NotFatalUntil::M163);
  }

  // The character boundary should be in the same subtree. Return a position
  // rooted at this position's anchor. This is necessary because we don't want
  // to return a position that might be in the shadow DOM when this position
  // is not.
  const AXNode* common_anchor = text_position->LowestCommonAnchor(*this);
  if (GetAnchor() == common_anchor) {
    text_position = text_position->CreateAncestorPosition(
        common_anchor, ax::mojom::MoveDirection::kBackward);
  } else if (options.boundary_behavior ==
             AXBoundaryBehavior::kStopAtAnchorBoundary) {
    // If the previous character position crosses the current anchor boundary
    // with StopAtAnchorBoundary, snap to the start of the current anchor.
    return CreatePositionAtStartOfAnchor();
  }

  // Even if the resulting position is right on a soft line break, affinity is
  // defaulted to downstream so that this method will always produce the same
  // result regardless of the direction of motion or the input affinity.
  text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;

  if (IsTreePosition()) {
    return text_position->AsTreePosition();
  }
  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextWordStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfWordPredicate),
      base::BindRepeating(&AtEndOfWordPredicate),
      base::BindRepeating(&GetWordStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousWordStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfWordPredicate),
      base::BindRepeating(&AtEndOfWordPredicate),
      base::BindRepeating(&GetWordStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextWordEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kForward,
                                   base::BindRepeating(&AtStartOfWordPredicate),
                                   base::BindRepeating(&AtEndOfWordPredicate),
                                   base::BindRepeating(&GetWordEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousWordEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kBackward,
                                   base::BindRepeating(&AtStartOfWordPredicate),
                                   base::BindRepeating(&AtEndOfWordPredicate),
                                   base::BindRepeating(&GetWordEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLineStartPosition(
    AXMovementOptions options) const {
  options.upstream_bounded = true;
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfLinePredicate),
      base::BindRepeating(&AtEndOfLinePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLineStartPosition(
    AXMovementOptions options) const {
  options.upstream_bounded = true;
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfLinePredicate),
      base::BindRepeating(&AtEndOfLinePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLineEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kForward,
                                   base::BindRepeating(&AtStartOfLinePredicate),
                                   base::BindRepeating(&AtEndOfLinePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLineEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kBackward,
                                   base::BindRepeating(&AtStartOfLinePredicate),
                                   base::BindRepeating(&AtEndOfLinePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextFormatStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfFormatPredicate),
      base::BindRepeating(&AtEndOfFormatPredicate),
      base::BindRepeating(&GetFormatStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousFormatStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfFormatPredicate),
      base::BindRepeating(&AtEndOfFormatPredicate),
      base::BindRepeating(&GetFormatStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextFormatEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfFormatPredicate),
      base::BindRepeating(&AtEndOfFormatPredicate),
      base::BindRepeating(&GetFormatEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousFormatEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfFormatPredicate),
      base::BindRepeating(&AtEndOfFormatPredicate),
      base::BindRepeating(&GetFormatEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextSentenceStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfSentencePredicate),
      base::BindRepeating(&AtEndOfSentencePredicate),
      base::BindRepeating(&GetSentenceStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousSentenceStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfSentencePredicate),
      base::BindRepeating(&AtEndOfSentencePredicate),
      base::BindRepeating(&GetSentenceStartOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextSentenceEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfSentencePredicate),
      base::BindRepeating(&AtEndOfSentencePredicate),
      base::BindRepeating(&GetSentenceEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousSentenceEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfSentencePredicate),
      base::BindRepeating(&AtEndOfSentencePredicate),
      base::BindRepeating(&GetSentenceEndOffsetsFunc));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextParagraphStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfParagraphPredicate),
      base::BindRepeating(&AtEndOfParagraphPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::
    CreateNextParagraphStartPositionSkippingEmptyParagraphs(
        AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfParagraphExcludingEmptyParagraphsPredicate),
      base::BindRepeating(
          &AtStartOfParagraphExcludingEmptyParagraphsPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousParagraphStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfParagraphPredicate),
      base::BindRepeating(&AtEndOfParagraphPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::
    CreatePreviousParagraphStartPositionSkippingEmptyParagraphs(
        AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfParagraphExcludingEmptyParagraphsPredicate),
      base::BindRepeating(
          &AtStartOfParagraphExcludingEmptyParagraphsPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextParagraphEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfParagraphPredicate),
      base::BindRepeating(&AtEndOfParagraphPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousParagraphEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfParagraphPredicate),
      base::BindRepeating(&AtEndOfParagraphPredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextPageStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kForward,
      base::BindRepeating(&AtStartOfPagePredicate),
      base::BindRepeating(&AtEndOfPagePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousPageStartPosition(
    AXMovementOptions options) const {
  return CreateBoundaryStartPosition(
      options, ax::mojom::MoveDirection::kBackward,
      base::BindRepeating(&AtStartOfPagePredicate),
      base::BindRepeating(&AtEndOfPagePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextPageEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kForward,
                                   base::BindRepeating(&AtStartOfPagePredicate),
                                   base::BindRepeating(&AtEndOfPagePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousPageEndPosition(
    AXMovementOptions options) const {
  return CreateBoundaryEndPosition(options, ax::mojom::MoveDirection::kBackward,
                                   base::BindRepeating(&AtStartOfPagePredicate),
                                   base::BindRepeating(&AtEndOfPagePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateBoundaryStartPosition(
    AXMovementOptions options,
    ax::mojom::MoveDirection move_direction,
    BoundaryConditionPredicate at_start_condition,
    BoundaryConditionPredicate at_end_condition,
    BoundaryTextOffsetsFunc get_start_offsets) const {
  AXPositionInstance text_position;
  if (!AtEndOfAnchor()) {
    // We could get a leaf text position at the end of its anchor, where
    // boundary start offsets would surely not be present. In such cases, we
    // need to normalize to the start of the next leaf anchor. We avoid making
    // this change when we are at the end of our anchor because this could
    // effectively shift the position forward.
    text_position = AsLeafTextPositionBeforeCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  if (text_position->IsNullPosition()) {
    return text_position;
  }

  // If true, we should not move the position any further.
  bool forward_upstream =
      options.upstream_bounded &&
      move_direction == ax::mojom::MoveDirection::kForward &&
      affinity() == ax::mojom::TextAffinity::kUpstream;

  // If true, we should skip the initial position and move at least once.
  bool backward_upstream =
      options.upstream_bounded &&
      move_direction == ax::mojom::MoveDirection::kBackward &&
      affinity() == ax::mojom::TextAffinity::kUpstream;

  if (backward_upstream ||
      (options.boundary_detection ==
           AXBoundaryDetection::kDontCheckInitialPosition &&
       !forward_upstream)) {
    text_position =
        text_position->CreateAdjacentLeafTextPosition(move_direction);
    if (text_position->IsNullPosition()) {
      // There is no adjacent position to move to; in such case, CrossBoundary
      // behavior shall return a null position, while any other behavior shall
      // fallback to return the initial position.
      if (options.boundary_behavior == AXBoundaryBehavior::kCrossBoundary) {
        return text_position;
      }

      return Clone();
    }
  }

  if (!forward_upstream && !at_start_condition.Run(text_position)) {
    text_position = text_position->CreatePositionAtNextOffsetBoundary(
        move_direction, get_start_offsets);

    while (!at_start_condition.Run(text_position)) {
      AXPositionInstance next_position;
      switch (move_direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          if (text_position->AtStartOfAnchor()) {
            next_position = text_position->CreatePreviousLeafTextPosition(
                base::BindRepeating(&AbortMoveAtRootBoundary));
          } else {
            text_position = text_position->CreatePositionAtStartOfAnchor();
            CHECK(!text_position->IsNullPosition(), base::NotFatalUntil::M163);
            continue;
          }
          break;
        case ax::mojom::MoveDirection::kForward:
          next_position = text_position->CreateNextLeafTextPosition(
              base::BindRepeating(&AbortMoveAtRootBoundary));
          break;
      }

      if (next_position->IsNullPosition()) {
        if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtAnchorBoundary) {
          switch (move_direction) {
            case ax::mojom::MoveDirection::kNone:
              NOTREACHED();
            case ax::mojom::MoveDirection::kBackward:
              return CreatePositionAtStartOfAnchor()
                  ->TryAsUnignoredPositionPreservingAnchor(
                      AXPositionAdjustmentBehavior::kMoveBackward);
            case ax::mojom::MoveDirection::kForward:
              return CreatePositionAtEndOfAnchor()
                  ->TryAsUnignoredPositionPreservingAnchor(
                      AXPositionAdjustmentBehavior::kMoveForward);
          }
        }

        if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtLastAnchorBoundary) {
          // We can't simply return the following position; break and after
          // this loop we'll try to do some adjustments to text_position.
          switch (move_direction) {
            case ax::mojom::MoveDirection::kNone:
              NOTREACHED();
            case ax::mojom::MoveDirection::kBackward:
              text_position = text_position->CreatePositionAtStartOfAnchor();
              break;
            case ax::mojom::MoveDirection::kForward:
              text_position = text_position->CreatePositionAtEndOfAnchor();
              break;
          }

          break;
        }

        return next_position->AsUnignoredPosition(
            AXPositionAdjustmentBehavior::kMoveForward);
      }

      // Continue searching for the next boundary start in the specified
      // direction until the next logical text position is reached.
      text_position = next_position->CreatePositionAtFirstOffsetBoundary(
          move_direction, get_start_offsets);

      // When moving forward and the first offset in a new anchor is not a
      // boundary start (e.g., offset 0 is not a format start because the
      // inter-node comparison shows no boundary), try subsequent offsets
      // within the same anchor before jumping to the next leaf. This is
      // essential for finding sub-node format boundaries from spelling/
      // grammar markers when the inter-node boundary detection does not
      // create a boundary at offset 0.
      if (move_direction == ax::mojom::MoveDirection::kForward &&
          !at_start_condition.Run(text_position) &&
          !get_start_offsets.is_null()) {
        AXPositionInstance next_in_anchor =
            text_position->CreatePositionAtNextOffsetBoundary(
                move_direction, get_start_offsets);
        if (*next_in_anchor != *text_position) {
          text_position = std::move(next_in_anchor);
          continue;
        }
      }
    }
  }

  // If the boundary is in the same subtree, return a position rooted at this
  // position's anchor. This is necessary because we don't want to return a
  // position that might be in the shadow DOM when this position is not.
  const AXNode* common_anchor = text_position->LowestCommonAnchor(*this);
  if (GetAnchor() == common_anchor) {
    text_position =
        text_position->CreateAncestorPosition(common_anchor, move_direction);
  } else if (options.boundary_behavior ==
             AXBoundaryBehavior::kStopAtAnchorBoundary) {
    switch (move_direction) {
      case ax::mojom::MoveDirection::kNone:
        NOTREACHED();
      case ax::mojom::MoveDirection::kBackward:
        text_position = CreatePositionAtStartOfAnchor()
                            ->TryAsUnignoredPositionPreservingAnchor(
                                AXPositionAdjustmentBehavior::kMoveBackward);
        break;
      case ax::mojom::MoveDirection::kForward:
        text_position = CreatePositionAtEndOfAnchor()
                            ->TryAsUnignoredPositionPreservingAnchor(
                                AXPositionAdjustmentBehavior::kMoveForward);
    }

    // Preserve affinity for forward upstream positions.
    if (forward_upstream) {
      text_position->affinity_ = ax::mojom::TextAffinity::kUpstream;
    }

    return text_position;
  }

  if (IsTreePosition()) {
    text_position = text_position->AsTreePosition();
  }

  AXPositionInstance unignored_position = text_position->AsUnignoredPosition(
      AXPositionAdjustmentBehavior::kMoveForward);

  // AsUnignoredPosition() returns a leaf position (or null), which is not
  // always what a given boundary behavior needs. Handle each behavior
  // separately.
  switch (options.boundary_behavior) {
    case AXBoundaryBehavior::kCrossBoundary:
      // Any unignored position is acceptable, including a leaf in another
      // subtree.
      break;
    case AXBoundaryBehavior::kStopAtAnchorBoundary:
      // The result must stay on this anchor, but normalizing to a leaf can
      // move it off the anchor it was rooted at above. Un-ignore it in a way
      // that keeps the anchor instead.
      unignored_position =
          text_position->TryAsUnignoredPositionPreservingAnchor(
              move_direction == ax::mojom::MoveDirection::kBackward
                  ? AXPositionAdjustmentBehavior::kMoveBackward
                  : AXPositionAdjustmentBehavior::kMoveForward);
      break;
    case AXBoundaryBehavior::kStopAtLastAnchorBoundary:
      // A null position means `text_position` is anchored in ignored content
      // at the end of the whole content. Adjust in the opposite direction to
      // return the last unignored position just before that ignored content.
      if (unignored_position->IsNullPosition()) {
        unignored_position = text_position->AsUnignoredPosition(
            AXPositionAdjustmentBehavior::kMoveBackward);
      }
      break;
  }

  unignored_position->affinity_ = forward_upstream
                                      ? ax::mojom::TextAffinity::kUpstream
                                      : ax::mojom::TextAffinity::kDownstream;

  return unignored_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateBoundaryEndPosition(
    AXMovementOptions options,
    ax::mojom::MoveDirection move_direction,
    BoundaryConditionPredicate at_start_condition,
    BoundaryConditionPredicate at_end_condition,
    BoundaryTextOffsetsFunc get_end_offsets) const {
  AXPositionInstance text_position;
  if (!AtStartOfAnchor()) {
    // We could get a leaf text position at the start of its anchor, where
    // boundary end offsets would surely not be present. In such cases, we
    // need to normalize to the end of the previous leaf anchor. We avoid
    // making this change when we are at the start of our anchor because this
    // could effectively shift the position backward.
    text_position = AsLeafTextPositionAfterCharacter();
  } else {
    text_position = AsLeafTextPosition();
  }

  if (text_position->IsNullPosition()) {
    return text_position;
  }

  if (options.boundary_detection ==
      AXBoundaryDetection::kDontCheckInitialPosition) {
    text_position =
        text_position->CreateAdjacentLeafTextPosition(move_direction);
    if (text_position->IsNullPosition()) {
      // There is no adjacent position to move to; in such case, CrossBoundary
      // behavior shall return a null position, while any other behavior shall
      // fallback to return the initial position.
      if (options.boundary_behavior == AXBoundaryBehavior::kCrossBoundary) {
        return text_position;
      }
      return Clone();
    }
  }

  if (!at_end_condition.Run(text_position)) {
    text_position = text_position->CreatePositionAtNextOffsetBoundary(
        move_direction, get_end_offsets);

    while (!at_end_condition.Run(text_position)) {
      AXPositionInstance next_position;
      switch (move_direction) {
        case ax::mojom::MoveDirection::kNone:
          NOTREACHED();
        case ax::mojom::MoveDirection::kBackward:
          next_position = text_position
                              ->CreatePreviousLeafTextPosition(
                                  base::BindRepeating(&AbortMoveAtRootBoundary))
                              ->CreatePositionAtEndOfAnchor();
          break;
        case ax::mojom::MoveDirection::kForward:
          if (text_position->AtEndOfAnchor()) {
            next_position = text_position->CreateNextLeafTextPosition(
                base::BindRepeating(&AbortMoveAtRootBoundary));
          } else {
            text_position = text_position->CreatePositionAtEndOfAnchor();
            CHECK(!text_position->IsNullPosition(), base::NotFatalUntil::M163);
            continue;
          }
          break;
      }

      if (next_position->IsNullPosition()) {
        if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtAnchorBoundary) {
          switch (move_direction) {
            case ax::mojom::MoveDirection::kNone:
              NOTREACHED();
            case ax::mojom::MoveDirection::kBackward:
              return CreatePositionAtStartOfAnchor()
                  ->TryAsUnignoredPositionPreservingAnchor(
                      AXPositionAdjustmentBehavior::kMoveBackward);
            case ax::mojom::MoveDirection::kForward:
              return CreatePositionAtEndOfAnchor()
                  ->TryAsUnignoredPositionPreservingAnchor(
                      AXPositionAdjustmentBehavior::kMoveForward);
          }
        }

        if (options.boundary_behavior ==
            AXBoundaryBehavior::kStopAtLastAnchorBoundary) {
          // We can't simply return the following position; break and after
          // this loop we'll try to do some adjustments to text_position.
          switch (move_direction) {
            case ax::mojom::MoveDirection::kNone:
              NOTREACHED();
            case ax::mojom::MoveDirection::kBackward:
              text_position = text_position->CreatePositionAtStartOfAnchor();
              break;
            case ax::mojom::MoveDirection::kForward:
              text_position = text_position->CreatePositionAtEndOfAnchor();
              break;
          }

          break;
        }

        return next_position->AsUnignoredPosition(
            AXPositionAdjustmentBehavior::kMoveBackward);
      }

      // Continue searching for the next boundary end in the specified
      // direction until the next logical text position is reached.
      text_position = next_position->CreatePositionAtFirstOffsetBoundary(
          move_direction, get_end_offsets);

      // When moving backward and the last offset in a new anchor is not a
      // boundary end (e.g., text_length is not a format end because the
      // inter-node comparison shows no boundary), try earlier offsets within
      // the same anchor before jumping to the previous leaf. This is
      // essential for finding sub-node format boundaries from spelling/
      // grammar markers.
      if (move_direction == ax::mojom::MoveDirection::kBackward &&
          !at_end_condition.Run(text_position) && !get_end_offsets.is_null()) {
        AXPositionInstance prev_in_anchor =
            text_position->CreatePositionAtNextOffsetBoundary(move_direction,
                                                              get_end_offsets);
        if (*prev_in_anchor != *text_position) {
          text_position = std::move(prev_in_anchor);
          continue;
        }
      }
    }
  }

  // If the boundary is in the same subtree, return a position rooted at this
  // position's anchor. This is necessary because we don't want to return a
  // position that might be in the shadow DOM when this position is not.
  const AXNode* common_anchor = text_position->LowestCommonAnchor(*this);
  if (GetAnchor() == common_anchor) {
    text_position =
        text_position->CreateAncestorPosition(common_anchor, move_direction);
  } else if (options.boundary_behavior ==
             AXBoundaryBehavior::kStopAtAnchorBoundary) {
    switch (move_direction) {
      case ax::mojom::MoveDirection::kNone:
        NOTREACHED();
      case ax::mojom::MoveDirection::kBackward:
        return CreatePositionAtStartOfAnchor()
            ->TryAsUnignoredPositionPreservingAnchor(
                AXPositionAdjustmentBehavior::kMoveBackward);
      case ax::mojom::MoveDirection::kForward:
        return CreatePositionAtEndOfAnchor()
            ->TryAsUnignoredPositionPreservingAnchor(
                AXPositionAdjustmentBehavior::kMoveForward);
    }
  }

  // If there is no ambiguity as to whether the position is at the end of
  // the current boundary or the start of the next boundary, an upstream
  // affinity should be reset to downstream in order to get consistent output
  // from this method, regardless of input affinity.
  //
  // Note that there could be no ambiguity if the boundary is either at the
  // start or the end of the current anchor, so we should always reset to
  // downstream affinity in those cases.
  if (text_position->affinity_ == ax::mojom::TextAffinity::kUpstream) {
    AXPositionInstance downstream_position =
        text_position->CloneWithDownstreamAffinity();
    if (downstream_position->AtStartOfAnchor() ||
        downstream_position->AtEndOfAnchor() ||
        !downstream_position->AtStartOfLine()) {
      text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
    }
  }

  if (IsTreePosition()) {
    text_position = text_position->AsTreePosition();
  }

  if (options.boundary_behavior == AXBoundaryBehavior::kStopAtAnchorBoundary) {
    // With kStopAtAnchorBoundary, the result must stay on this same anchor.
    return text_position->TryAsUnignoredPositionPreservingAnchor(
        move_direction == ax::mojom::MoveDirection::kBackward
            ? AXPositionAdjustmentBehavior::kMoveBackward
            : AXPositionAdjustmentBehavior::kMoveForward);
  }

  AXPositionInstance unignored_position = text_position->AsUnignoredPosition(
      AXPositionAdjustmentBehavior::kMoveBackward);
  // If there are no unignored positions then `text_position` is anchored in
  // ignored content at the start or end of the whole content. For
  // `kStopAtLastAnchorBoundary`, try to adjust in the opposite direction to
  // return a position within the whole content just before crossing into the
  // ignored content. This will be the last unignored anchor boundary.
  if (unignored_position->IsNullPosition() &&
      options.boundary_behavior ==
          AXBoundaryBehavior::kStopAtLastAnchorBoundary) {
    unignored_position = text_position->AsUnignoredPosition(
        AXPositionAdjustmentBehavior::kMoveForward);
  }
  return unignored_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextAnchorPosition() const {
  return CreateNextAnchorPosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousAnchorPosition() const {
  return CreatePreviousAnchorPosition(
      base::BindRepeating(&DefaultAbortMovePredicate));
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsBeforeInDisjointTextAnchors(
    const AXPosition& other) const {
  const AXPositionInstance start_leaf = AsLeafTextPosition();
  const AXPositionInstance end_leaf = other.AsLeafTextPosition();
  if (start_leaf->IsNullPosition() || end_leaf->IsNullPosition() ||
      start_leaf->IsIgnored() || end_leaf->IsIgnored() ||
      start_leaf->AtEndOfAnchor() || end_leaf->AtStartOfAnchor()) {
    return false;
  }

  const AXNode* start_anchor = start_leaf->GetAnchor();
  const AXNode* end_anchor = end_leaf->GetAnchor();
  const AXNode* parent = start_anchor->GetParent();
  if (parent && parent == end_anchor->GetParent()) {
    return start_anchor->GetIndexInParent() < end_anchor->GetIndexInParent();
  }
  const std::optional<int> anchor_order = start_anchor->CompareTo(*end_anchor);
  return anchor_order && *anchor_order < 0 &&
         !end_anchor->IsDescendantOfCrossingTreeBoundary(start_anchor);
}

template <class AXPositionType, class AXNodeType>
std::optional<int> AXPosition<AXPositionType, AXNodeType>::CompareTo(
    const AXPosition& other) const {
  if (IsNullPosition() || other.IsNullPosition()) {
    if (IsNullPosition() && other.IsNullPosition()) {
      return 0;
    }
    return std::nullopt;
  }
  // Valid positions are required for comparison. Use `AsValidPosition`
  // or `SnapToMaxTextOffsetIfBeyond` before calling `CompareTo` or making
  // comparisons.
  // TODO(crbug.com/582444065): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK(IsValid());
  DCHECK(other.IsValid());

  if (GetAnchor() == other.GetAnchor()) {
    return SlowCompareTo(other);  // No optimization is necessary.
  }

  // Ancestor positions are expensive to compute. If possible, we will avoid
  // doing so by computing the ancestor chain of the two positions' anchors.
  // If the lowest common ancestor is neither position's anchor, we can use
  // the order of the first uncommon ancestors as a proxy for the order of the
  // positions. Obviously, this heuristic cannot be used if one position is
  // the ancestor of the other.
  //
  // In order to do that, we need to normalize text positions at the end of an
  // anchor to equivalent positions at the start of the next anchor. Ignored
  // positions are a special case in that they need to be shifted to the
  // nearest unignored position in order to be normalized. That shifting can
  // change the comparison result, so if we have an ignored position, we must
  // use a different, slower method which does away with many of our
  // optimizations.
  if (IsIgnored() || other.IsIgnored()) {
    return SlowCompareTo(other);
  }

  // Check for ancestor anchors before the normalization below, which can
  // move a position into another subtree.
  if (GetAnchor()->IsDescendantOfCrossingTreeBoundary(other.GetAnchor()) ||
      other.GetAnchor()->IsDescendantOfCrossingTreeBoundary(GetAnchor())) {
    return SlowCompareTo(other);
  }

  // Normalize a pair of text positions at the end of an anchor to equivalent
  // positions at the start of the next anchor. This will potentially make the
  // two positions not be ancestors of one another, if they originally were.
  AXPositionInstance normalized_this_position = Clone();
  AXPositionInstance normalized_other_position = other.Clone();
  if (IsTextPosition() && other.IsTextPosition()) {
    normalized_this_position =
        normalized_this_position->AsLeafTextPositionBeforeCharacter();
    normalized_other_position =
        normalized_other_position->AsLeafTextPositionBeforeCharacter();
  }

  if (normalized_this_position->IsNullPosition() ||
      normalized_other_position->IsNullPosition()) {
    // One or both positions normalized to a position past the end of the
    // whole content. Since we don't know if one position is the ancestor of
    // the other, or if the two positions have different text offsets at
    // their common ancestor, we need to use the slow path.
    return SlowCompareTo(other);
  }

  // `AsLeafTextPositionBeforeCharacter` keeps a text position at the end of
  // its anchor only when that position is followed by a generated newline,
  // i.e. it is at the end of a paragraph. Such a position was not moved to
  // the start of the next text anchor, so the order of the first uncommon
  // ancestors (computed below) is no longer guaranteed to reflect the order
  // of the two positions in the tree's text representation. For example, an
  // unignored empty object that sits between the end of the paragraph and
  // the next text contributes no text and is skipped when normalizing a
  // position anchored to it, but it still occupies its own slot among the
  // uncommon ancestors. The two methods would then disagree on whether a
  // position in that empty object is after or at the end of the paragraph.
  // Defer to "SlowCompareTo", which compares equivalent ancestor positions,
  // including their affinity, on the common anchor.
  //
  // ++1 kRootWebArea
  // ++++2 kGenericContainer kIsLineBreakingObject
  // ++++++3 kTextField "Hello"
  // ++++++++4 kStaticText "Hello"
  // ++++++++++5 kInlineTextBox "Hello"
  // ++++++6 kGenericContainer kIsLineBreakingObject (empty, unignored)
  // ++++++7 kButton "Go"
  // ++++++++8 kStaticText "Go"
  // ++++++++++9 kInlineTextBox "Go"
  //
  // TextPosition anchor_id=5 text_offset=5 (annotated_text=Hello<>) is kept
  // as is, because a generated newline separates it from "Go", while
  // TextPosition anchor_id=6 text_offset=0 is normalized to anchor_id=9
  // text_offset=0, i.e. after the generated newline.
  if (normalized_this_position->IsTextPosition() &&
      normalized_other_position->IsTextPosition() &&
      (normalized_this_position->AtEndOfAnchor() ||
       normalized_other_position->AtEndOfAnchor())) {
    return SlowCompareTo(other);
  }

  // Compute the ancestor stacks of both positions and walk them ourselves
  // rather than calling `LowestCommonAnchor`. That way, we can discover the
  // first uncommon ancestors which we need to use in order to compare the two
  // positions.
  const AXNode* common_anchor = nullptr;
  base::stack<AXNode*> our_ancestors =
      normalized_this_position->GetAncestorAnchors();
  base::stack<AXNode*> other_ancestors =
      normalized_other_position->GetAncestorAnchors();
  while (!our_ancestors.empty() && !other_ancestors.empty() &&
         our_ancestors.top() == other_ancestors.top()) {
    common_anchor = our_ancestors.top();
    our_ancestors.pop();
    other_ancestors.pop();
  }

  if (!common_anchor) {
    return std::nullopt;
  }

  // If each position has an uncommon ancestor node, we can compare those
  // instead of needing to compute ancestor positions. Otherwise we need to
  // use "SlowCompareTo". Also, if the two positions became equivalent after
  // being normalized above, we can't compare using this optimized method. We
  // need to use "SlowCompareTo", because affinity information would have been
  // lost during the normalization process. See comments in "SlowCompareTo"
  // for an explanation of how affinity could affect the comparison. If one
  // position is the ancestor of the other, we need to use "SlowCompareTo",
  // especially if either or both positions are text positions, because the
  // conversion to tree positions below would lose information that could
  // affect the comparison. In the case where the positions are ancestors of
  // one another, but they are both tree positions, using the "SlowCompareTo"
  // method will not affect performance, so we still opt for that. Note that
  // determining whether two positions are ancestors of one another could
  // easily be accomplished by checking if there are any ancestors left after
  // removing the common ancestor anchor from either position's ancestor
  // stack.
  if (our_ancestors.empty() || other_ancestors.empty()) {
    return SlowCompareTo(other);
  }

  // Defer to "SlowCompareTo" when the common anchor is a leaf node for tree
  // positions. Such a leaf can only have a tree position before or after it,
  // not between its children.
  if (IsLeafNodeForTreePosition(*common_anchor)) {
    return SlowCompareTo(other);
  }

  AXPositionInstance this_uncommon_tree_position =
      CreateTreePositionAtStartOfAnchor(*our_ancestors.top());
  int this_uncommon_ancestor_index =
      this_uncommon_tree_position->AnchorIndexInParent();
  AXPositionInstance other_uncommon_tree_position =
      CreateTreePositionAtStartOfAnchor(*other_ancestors.top());
  int other_uncommon_ancestor_index =
      other_uncommon_tree_position->AnchorIndexInParent();
  DCHECK_NE(this_uncommon_ancestor_index, other_uncommon_ancestor_index)
      << "Deepest uncommon ancestors should truly be uncommon, i.e. not "
         "the same.";
  int result = this_uncommon_ancestor_index - other_uncommon_ancestor_index;

  // On platforms that support embedded objects, if a text position is within
  // an embedded object and if it is not at the start of that object, the
  // resulting ancestor position should be adjusted to point after the
  // embedded object. Otherwise, assistive software will not be able to get
  // out of the embedded object if its text is not editable when navigating by
  // character or by word. The "SlowCompareTo" method can handle such corner
  // cases. For some reproduction steps see https://crbug.com/1057831.
  //
  // For example, look at the following accessibility tree and the two example
  // text positions together with their equivalent ancestor positions.
  // ++1 kRootWebArea
  // ++++2 kTextField "Before<embedded_object>after"
  // ++++++3 kStaticText "Before"
  // ++++++++4 kInlineTextBox "Before"
  // ++++++5 kImage "Test image"
  // ++++++6 kStaticText "after"
  // ++++++++7 kInlineTextBox "after"
  //
  // Note that the alt text of an image cannot be navigated with cursor
  // left/right, even when the rest of the contents are in a contenteditable.
  //
  // 1. Ancestor position should not be adjusted:
  // TextPosition anchor_id=kImage text_offset=0 affinity=downstream
  // annotated_text=<T>est image
  //
  // AncestorTextPosition anchor_id=kTextField text_offset=6
  // affinity=downstream annotated_text=Before<embedded_object>after
  //
  // 2. Ancestor position should be adjusted:
  // TextPosition anchor_id=kImage text_offset=1 affinity=downstream
  // annotated_text=T<e>st image
  //
  // AncestorTextPosition anchor_id=kTextField text_offset=7
  // affinity=downstream annotated_text=Beforeembedded_object<a>fter
  //
  // Note that since the adjustment to the distance between the ancestor
  // positions could at most be by one, we skip doing this check if the
  // ancestor positions have a distance of more than one since it can never
  // change the outcome of the comparison. We also don't need to perform an
  // adjustment if one of the positions is not right after the "object
  // replacement character" representing the object inside which the other
  // position is located, hence the `AtStartOfAnchor()` and
  // `IsEmbeddedObjectInParent()` checks.
  if (abs(result) == 1 &&
      ((IsTextPosition() && !AtStartOfAnchor() &&
        this_uncommon_tree_position->IsEmbeddedObjectInParent()) ||
       (other.IsTextPosition() && !other.AtStartOfAnchor() &&
        other_uncommon_tree_position->IsEmbeddedObjectInParent()))) {
    return SlowCompareTo(other);
  }

#if DCHECK_IS_ON()
  // Validate the optimization against the non-optimized version of the
  // method.
  int slow_result = SlowCompareTo(other).value();
  DCHECK((result == 0 && slow_result == 0) || (result < 0 && slow_result < 0) ||
         (result > 0 && slow_result > 0))
      << result << " vs. " << slow_result;
#endif  // DCHECK_IS_ON()

  return result;
}

template <class AXPositionType, class AXNodeType>
std::optional<int> AXPosition<AXPositionType, AXNodeType>::SlowCompareTo(
    const AXPosition& other) const {
  if (IsNullPosition() && other.IsNullPosition()) {
    return 0;
  }
  if (IsNullPosition() || other.IsNullPosition()) {
    return std::nullopt;
  }

  // If both positions share an anchor and either one is a text position, or
  // both are tree positions, we can do a straight comparison of text offsets
  // or child indices.
  if (GetAnchor() == other.GetAnchor()) {
    std::optional<int> optional_result;
    ax::mojom::TextAffinity this_affinity;
    ax::mojom::TextAffinity other_affinity;

    if (IsTextPosition()) {
      AXPositionInstance other_text_position = other.AsTextPosition();
      optional_result = text_offset_ - other_text_position->text_offset_;
      this_affinity = affinity();
      other_affinity = other_text_position->affinity();
    } else if (other.IsTextPosition()) {
      AXPositionInstance this_text_position = AsTextPosition();
      optional_result = this_text_position->text_offset_ - other.text_offset_;
      this_affinity = this_text_position->affinity();
      other_affinity = other.affinity();
    }

    if (optional_result) {
      // Only when the two positions are otherwise equivalent will affinity
      // play a role.
      if (*optional_result != 0) {
        return optional_result;
      }

      if (this_affinity == ax::mojom::TextAffinity::kUpstream &&
          other_affinity == ax::mojom::TextAffinity::kDownstream) {
        return -1;
      }
      if (this_affinity == ax::mojom::TextAffinity::kDownstream &&
          other_affinity == ax::mojom::TextAffinity::kUpstream) {
        return 1;
      }

      return optional_result;
    }

    return child_index_ - other.child_index_;
  }

  // It is potentially costly to compute the parent position of a text
  // position, whilst computing the parent position of a tree position is
  // really inexpensive. In order to find the lowest common ancestor position,
  // especially if that ancestor is all the way up to the root of the tree,
  // computing the parent position will need to be done repeatedly. We avoid
  // the performance hit by converting both positions to tree positions and
  // only falling back to computing ancestor text positions if at least one
  // position is a text position and they don't have the same anchor.
  //
  // Essentially, the question we need to answer is: "When are two non
  // equivalent positions going to erroneously have the same lowest common
  // ancestor position when converted to tree positions as the ones they had
  // before the conversion?" In other words, when will
  // "this->AsTreePosition()->LowestCommonAncestorPosition(*other.AsTreePosition())
  // ==
  // other.AsTreePosition()->LowestCommonAncestorPosition(*this->AsTreePosition())"?
  // The answer is either when they have the same anchor and at least one is a
  // text position, (a case that was dealt with in the previous block), or
  // when at least one is a text position and one is an ancestor position of
  // the other. In all other cases, no information will be lost when
  // converting to tree positions.

  const AXNode* common_anchor = this->LowestCommonAnchor(other);
  if (!common_anchor) {
    return std::nullopt;
  }

  // If either of the two positions is a text position, and if one position is
  // an ancestor of the other, we need to compare using text positions,
  // because converting to tree positions will potentially lose information if
  // the text offset is anything other than 0 or `MaxTextOffset()`.
  if (IsTextPosition() || other.IsTextPosition()) {
    std::optional<int> optional_result;
    ax::mojom::TextAffinity this_affinity;
    ax::mojom::TextAffinity other_affinity;

    // The following two "if" blocks deal with comparisons between two
    // positions (one of which is a text position) that are ancestors of one
    // another. The third "if" block deals with comparisons between two text
    // positions that may or may not be ancestors of one another. Obviously,
    // in the case of two text positions, affinity could always play a role
    // (see comment in the relevant "if" block for an example). For the first
    // two cases, affinity still needs to be taken into consideration because
    // an "object replacement character" could be used to represent child
    // nodes in the text of their parents. Here is an example of how affinity
    // can influence a text/tree position comparison.
    //
    // 1 kRootWebArea
    // ++2 kGenericContainer
    // "<embedded_object_character><embedded_object_character>"
    // ++3 kButton "Line 1"
    // ++++++4 kStaticText "Line 1"
    // ++++++++5 kInlineTextBox "Line 1"
    // ++++6 kImage "<embedded_object_character>" kIsLineBreakingObject
    //
    // TextPosition anchor_id=5 text_offset=2 affinity=downstream
    // annotated_text=Li<n>e 1
    //
    // TreePosition anchor_id=6 child_index=BEFORE_TEXT
    //
    // The `LowestCommonAncestor` for both will differ in its affinity:
    // TextPosition anchor_id=2 text_offset=1 affinity=...
    // annotated_text=embedded_object_character<embedded_object_character>
    //
    // The text position would create a kUpstream position, while the tree
    // position would create a kDownstream position.

    if (GetAnchor() == common_anchor) {
      DCHECK_EQ(AsTextPosition()->GetAnchor(), common_anchor)
          << "AsTextPosition() should never modify the position's anchor.";
      // This text position's anchor is the common ancestor of the other text
      // position's anchor. We don't need to compute the ancestor position of
      // this position at the common anchor, since we already have it.
      //
      // Note that we convert the other position to an ancestor text position
      // using a forward direction, so that if there are any "object
      // replacement characters", two positions one inside the character and
      // one after it would compare as equivalent. Otherwise, screen readers
      // might get stuck inside embedded objects while navigating by character
      // or word. For some reproduction steps see https://crbug.com/1057831.
      // Per the IAccessible2 Spec, any selection that partially selects text
      // inside an embedded object, should select the entire "object
      // replacement character" in the parent object where the character
      // appears.

      AXPositionInstance other_text_position =
          other.AsTextPosition()->CreateAncestorPosition(
              common_anchor, ax::mojom::MoveDirection::kForward);
      CHECK_EQ(other_text_position->GetAnchor(), common_anchor,
               base::NotFatalUntil::M163);
      other_affinity = other_text_position->affinity();
      AXPositionInstance this_text_position = AsTextPosition();
      this_affinity = this_text_position->affinity();
      optional_result = this_text_position->text_offset() -
                        other_text_position->text_offset();
    } else if (other.GetAnchor() == common_anchor) {
      DCHECK_EQ(other.AsTextPosition()->GetAnchor(), common_anchor)
          << "AsTextPosition() should never modify the position's anchor.";
      // The other text position's anchor is the common ancestor of this text
      // position's anchor. We don't need to compute the ancestor position of
      // the other position at the common anchor, since we already have it.
      //
      // Note that we convert this position to an ancestor text position using
      // a forward direction, so that if there are any "object replacement
      // characters", two positions one inside the character and one after it
      // would compare as equivalent. Otherwise, screen readers might get
      // stuck inside embedded objects while navigating by character or word.
      // For some reproduction steps see https://crbug.com/1057831.
      // Per the IAccessible2 Spec, any selection that partially selects text
      // inside an embedded object, should select the entire "object
      // replacement character" in the parent object where the character
      // appears.

      AXPositionInstance this_text_position =
          AsTextPosition()->CreateAncestorPosition(
              common_anchor, ax::mojom::MoveDirection::kForward);
      CHECK_EQ(this_text_position->GetAnchor(), common_anchor,
               base::NotFatalUntil::M163);
      this_affinity = this_text_position->affinity();
      AXPositionInstance other_text_position = other.AsTextPosition();
      other_affinity = other_text_position->affinity();
      optional_result = this_text_position->text_offset() -
                        other_text_position->text_offset();
    } else if (IsTextPosition() && other.IsTextPosition()) {
      // We should compute and compare using the common ancestor text
      // position. Computing an ancestor text position will automatically take
      // affinity into consideration. It will also normalize text positions at
      // the end of their anchors to equivalent positions at the start of the
      // next anchor. Additionally, it would normalize positions within
      // "object replacement characters" to before the character, because the
      // two positions are not ancestors of one another and thus the special
      // case (see previous block) defined in the IAccessible2 Spec doesn't
      // apply. This process would maintain the characteristics of text
      // position comparisons, since a particular offset in the tree's text
      // representation could refer to multiple equivalent positions which are
      // anchored to different nodes in the tree, i.e. nodes which are
      // adjacent, or nodes that are at different levels of the tree.
      //
      // Here is an example of how affinity can influence a text position
      // comparison when at a line boundary:
      //
      // 1 kRootWebArea
      // ++2 kTextField "Line 1Line 2"
      // ++++3 kStaticText "Line 1"
      // ++++++4 kInlineTextBox "Line 1"
      // ++++5 kGenericContainer kIsLineBreakingObject
      // ++++++6 kStaticText "Line 2"
      // ++++++++7 kInlineTextBox "Line 2"
      //
      // TextPosition anchor_id=4 text_offset=6 affinity=downstream
      // annotated_text=Line 1<>
      //
      // TextPosition anchor_id=7 text_offset=0 affinity=downstream
      // annotated_text=<L>ine 2
      //
      // The `LowestCommonAncestor` for both will differ only in its affinity:
      // TextPosition anchor_id=2 text_offset=6 affinity=...
      // annotated_text=Line 1<L>ine 2
      //
      // anchor_id=4 would create a kUpstream position, while anchor_id=7
      // would create a kDownstream position.

      AXPositionInstance this_text_position_ancestor = CreateAncestorPosition(
          common_anchor, ax::mojom::MoveDirection::kBackward);
      AXPositionInstance other_text_position_ancestor =
          other.CreateAncestorPosition(common_anchor,
                                       ax::mojom::MoveDirection::kBackward);
      CHECK(this_text_position_ancestor->IsTextPosition(),
            base::NotFatalUntil::M163);
      CHECK(other_text_position_ancestor->IsTextPosition(),
            base::NotFatalUntil::M163);

      optional_result = this_text_position_ancestor->text_offset() -
                        other_text_position_ancestor->text_offset();

      // If the offsets are equal, compute ancestor positions using a forward
      // direction so that a position inside an "object replacement character"
      // compares after a position before the character.
      if (*optional_result == 0) {
        this_text_position_ancestor = CreateAncestorPosition(
            common_anchor, ax::mojom::MoveDirection::kForward);
        other_text_position_ancestor = other.CreateAncestorPosition(
            common_anchor, ax::mojom::MoveDirection::kForward);
        optional_result = this_text_position_ancestor->text_offset() -
                          other_text_position_ancestor->text_offset();
      }

      this_affinity = this_text_position_ancestor->affinity();
      other_affinity = other_text_position_ancestor->affinity();
    }

    if (optional_result) {
      // Only when the two positions are otherwise equivalent will affinity
      // play a role.
      if (*optional_result != 0) {
        return optional_result;
      }

      if (this_affinity == ax::mojom::TextAffinity::kUpstream &&
          other_affinity == ax::mojom::TextAffinity::kDownstream) {
        return -1;
      }
      if (this_affinity == ax::mojom::TextAffinity::kDownstream &&
          other_affinity == ax::mojom::TextAffinity::kUpstream) {
        return 1;
      }

      return optional_result;
    }
  }

  // Both positions are tree positions. We should normalize all tree positions
  // to the beginning of their anchors, unless one of the positions is the
  // ancestor of the other. In the latter case, such a normalization would
  // potentially lose information if performed on any of the two positions.
  //
  // ++kRootWebArea "<embedded_object><embedded_object>"
  // ++++kParagraph "Paragraph1"
  // ++++kParagraph "paragraph2"
  // A tree position at the end of the root web area and a tree position at
  // the end of the second paragraph should compare as equal. Normalizing any
  // of the two positions to the start of their respective anchors would make
  // the two positions unequal.
  //
  // Unlike text positions, two tree positions on two adjacent anchors, (the
  // first position at the end of its anchor, (i.e. an "after children"
  // position), and the other at its beginning), should not compare as equal.
  // This is because each position in the tree is unique, unlike an offset in
  // the tree's text representation which can refer to more than one tree
  // position. Meanwhile, affinity does not play any role in this case, since
  // except for "after children" positions, tree positions are collapsed to
  // the beginning of their parent node when computing their parent position.

  AXPositionInstance this_normalized_tree_position = AsTreePosition();
  AXPositionInstance other_normalized_tree_position = other.AsTreePosition();
  if (GetAnchor() != common_anchor &&
      other_normalized_tree_position->GetAnchor() != common_anchor) {
    // None of the positions is the ancestor of the other, so normalization
    // could go ahead.
    this_normalized_tree_position =
        this_normalized_tree_position->CreatePositionAtStartOfAnchor();
    other_normalized_tree_position =
        other_normalized_tree_position->CreatePositionAtStartOfAnchor();
  }

  AXPositionInstance this_tree_position_ancestor =
      this_normalized_tree_position->CreateAncestorPosition(
          common_anchor, ax::mojom::MoveDirection::kBackward);
  AXPositionInstance other_tree_position_ancestor =
      other_normalized_tree_position->CreateAncestorPosition(
          common_anchor, ax::mojom::MoveDirection::kBackward);
  CHECK(this_tree_position_ancestor->IsTreePosition(),
        base::NotFatalUntil::M163);
  CHECK(other_tree_position_ancestor->IsTreePosition(),
        base::NotFatalUntil::M163);
  return this_tree_position_ancestor->child_index_ -
         other_tree_position_ancestor->child_index_;
}

template <class AXPositionType, class AXNodeType>
void AXPosition<AXPositionType, AXNodeType>::SnapToMaxTextOffsetIfBeyond() {
  int max_text_offset = MaxTextOffset();
  if (text_offset_ > max_text_offset) {
    text_offset_ = max_text_offset;
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInEmptyObject() const {
  if (IsNullPosition()) {
    return false;
  }

  return IsEmptyObject(*GetAnchor());
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInUnignoredEmptyObject() const {
  return GetAnchor() && !GetAnchor()->IsIgnored() && IsInEmptyObject();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType,
                AXNodeType>::EmptyObjectShouldProvideNameFromAttribute() const {
  CHECK(IsInUnignoredEmptyObject(), base::NotFatalUntil::M163);
  return GetAnchor()->GetNameFrom() == ax::mojom::NameFrom::kAttribute &&
         !IsImage(GetAnchor()->GetRole()) &&
         !GetAnchor()->GetNameUTF16().empty();
}

template <class AXPositionType, class AXNodeType>
AXNode* AXPosition<AXPositionType, AXNodeType>::GetEmptyObjectAncestorNode()
    const {
  if (!GetAnchor()) {
    return nullptr;
  }

  if (!GetAnchor()->IsIgnored()) {
    // The only cases where a descendant of an empty object can be unignored
    // is when on Windows we are inside of a collapsed popup button which is
    // the parent of a menu list popup, or on all platforms inside a generic
    // container that is the child of an empty text field.
    if (AXNode* popup_button =
            GetAnchor()->GetCollapsedMenuListSelectAncestor()) {
      return popup_button;
    }

    if (GetAnchorRole() == ax::mojom::Role::kGenericContainer &&
        !AnchorUnignoredChildCount()) {
      return GetAnchor()->GetTextFieldAncestor();
    }

    return nullptr;
  }

  // The first unignored ancestor is necessarily the empty object if this node
  // is the descendant of an empty object.
  AXNode* ancestor_node = GetLowestUnignoredAncestor();
  if (!ancestor_node) {
    return nullptr;
  }

  AXPositionInstance position =
      CreateTextPosition(*ancestor_node, 0 /* text_offset */,
                         ax::mojom::TextAffinity::kDownstream);
  if (position->IsInUnignoredEmptyObject()) {
    return ancestor_node;
  }

  return nullptr;
}

template <class AXPositionType, class AXNodeType>
void AXPosition<AXPositionType, AXNodeType>::swap(AXPosition& other) {
  std::swap(kind_, other.kind_);
  std::swap(tree_id_, other.tree_id_);
  std::swap(anchor_id_, other.anchor_id_);
  std::swap(child_index_, other.child_index_);
  std::swap(text_offset_, other.text_offset_);
  std::swap(affinity_, other.affinity_);
  // We explicitly don't swap any cached members.
  name_ = std::u16string();
  other.name_ = std::u16string();
}

template <class AXPositionType, class AXNodeType>
std::u16string AXPosition<AXPositionType, AXNodeType>::GetText(
    const AXEmbeddedObjectBehavior embedded_object_behavior) const {
  if (IsNullPosition()) {
    return std::u16string();
  }

  switch (embedded_object_behavior) {
    case AXEmbeddedObjectBehavior::kSuppressCharacter:
      return GetAnchor()->GetTextContentUTF16();
    case AXEmbeddedObjectBehavior::kExposeCharacterForHypertext:
      // Special case, if a position's anchor node has only ignored
      // descendants, i.e., it appears to be empty to assistive software, on
      // some platforms we need to still treat it as a character and a word
      // boundary. We achieve this by adding an embedded object character in
      // the text representation used by this class, but we don't expose that
      // character to assistive software that tries to retrieve the node's
      // text content.
      if (IsInUnignoredEmptyObject()) {
        return AXNode::kEmbeddedObjectCharacterUTF16;
      }
      return GetAnchor()->GetHypertext();
    case AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent:
      // For UIA, we still have the notion of embedded object characters for
      // text navigation purposes. I.e. when AT's need to navigate around
      // nodes and elements which are empty and should then be exposed as
      // embedded object characters.
      //
      // According to the spec, we should favor author supplied names over
      // names from content. However, trying to fulfill this in every case
      // leads to bugs in the UIA implementation in the TextRangeProvider
      // since we create leaf text positions, which means that they will
      // always have name from content. As such, for now we are
      // implementing this special case where we will only return the author
      // specified name if NameFrom is kAttribute and the name is not empty.
      // Even though a case like:
      // <button aria-label="label">hello</button>
      // Should have its name exposed as "label" according to the spec
      // but we will expose "hello" instead.
      // Exposing the aria label here would make us expose text that isn't on
      // a leaf position, and throughout our UIA implementation, we always
      // assume and expect to be on leaf positions. Exposing the label
      // when it has text from content would effectively hide the subtree
      // from UIA ATs
      // https://www.w3.org/TR/accname-1.1/#mapping_additional_nd_te

      if (IsInUnignoredEmptyObject()) {
        if (EmptyObjectShouldProvideNameFromAttribute()) {
          return GetAnchor()->GetNameUTF16();
        }
        return AXNode::kEmbeddedObjectCharacterUTF16;
      }
      // However, for UIA, we don't want to expose the Hypertext like the
      // kExposeCharacterForHypertext case does, since that computation for
      // Hypertext is IA2-specific. Instead, UIA needs the text contents of
      // the node, which is what GetTextContentUTF16() returns.
      return GetAnchor()->GetTextContentUTF16();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsPointingToLineBreak() const {
  if (IsNullPosition()) {
    return false;
  }

  // The position might be an ancestor position that does not currently point
  // to a line break node, but once resolved to a leaf position, it might do
  // so. This could only occur when we have a text position, because tree
  // positions do not point to text unless they are anchored directly to a
  // text node.
  if (IsTextPosition()) {
    AXPositionInstance leaf_text_position = AsLeafTextPosition();
    CHECK(leaf_text_position->GetAnchor(), base::NotFatalUntil::M163);
    if (leaf_text_position->GetAnchor()->IsLineBreak()) {
      return true;
    }
    std::u16string text = leaf_text_position->GetText();
    if (text.empty() ||
        static_cast<size_t>(leaf_text_position->text_offset()) >=
            text.length()) {
      return false;
    }
    return text[leaf_text_position->text_offset()] == '\n';
  }

  // Tree position.
  return GetAnchor()->IsLineBreak();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInTextObject() const {
  if (IsNullPosition()) {
    return false;
  }
  return GetAnchor()->IsText();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInTextField() const {
  if (IsNullPosition()) {
    return false;
  }
  return GetAnchor()->data().IsTextField();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInWhiteSpace() const {
  if (IsNullPosition()) {
    return false;
  }
  if (GetAnchor()->IsLineBreak()) {
    return true;  // A <br> or a text node whose contents is a single '\n'.
  }
  std::u16string text = GetText();
  // `base::ContainsOnlyChars` returns true if the text is empty, which is not
  // what we want here because the empty text is not the same as text with
  // only whitespace characters. So, we explicitly exclude that possibility.
  return !text.empty() && base::ContainsOnlyChars(text, base::kWhitespaceUTF16);
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::MaxTextOffset(
    const AXEmbeddedObjectBehavior embedded_object_behavior) const {
  if (IsNullPosition()) {
    return INVALID_OFFSET;
  }

  switch (embedded_object_behavior) {
    case AXEmbeddedObjectBehavior::kSuppressCharacter:
      // TODO(nektar): Switch to anchor->GetTextContentLengthUTF8() after
      // AXPosition switches to using UTF8.
      return GetAnchor()->GetTextContentLengthUTF16();
    case AXEmbeddedObjectBehavior::kExposeCharacterForHypertext:
      // Special case: If a node has only ignored descendants, i.e., it
      // appears to be empty to assistive software, on some platforms we need
      // to still treat it as a character and a word boundary. We achieve this
      // by adding an "object replacement character" in the accessibility
      // tree's text representation, but we don't expose that character to
      // assistive software that tries to retrieve the node's text content or
      // hypertext.
      if (IsInUnignoredEmptyObject()) {
        return AXNode::kEmbeddedObjectCharacterLengthUTF16;
      }
      return static_cast<int>(GetAnchor()->GetHypertext().length());
    case AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent:
      // For UIA, we still have the notion of embedded object characters for
      // text navigation purposes. I.e. when AT's need to navigate around
      // nodes and elements which are empty and should then be exposed as
      // embedded object characters, and as such we need to return the length
      // of the embedded object character when calculating the `MaxTextOffset`
      // for these nodes.
      //
      // According to the spec, we should favor author supplied names over
      // names from content. However, trying to fulfill this in every case
      // leads to bugs in the UIA implementation in the TextRangeProvider
      // since we create leaf text positions, which means that they will
      // always have name from content. As such, for now we are
      // implementing this special case where we will only return the author
      // specified name if NameFrom is kAttribute and the name is not empty.
      if (IsInUnignoredEmptyObject()) {
        if (EmptyObjectShouldProvideNameFromAttribute()) {
          return (int)GetAnchor()->GetNameUTF16().length();
        }
        return AXNode::kEmbeddedObjectCharacterLengthUTF16;
      }
      // However, for UIA, we don't want to expose the Hypertext like the
      // kExposeCharacterForHypertext case does, since that computation for
      // Hypertext is IA2-specific. Instead, UIA needs the text contents of
      // the node, so for `MaxTextOffset()` we should return the length of the
      // text content.
      return GetAnchor()->GetTextContentLengthUTF16();
  }
}

template <class AXPositionType, class AXNodeType>
ax::mojom::Role AXPosition<AXPositionType, AXNodeType>::GetRole() const {
  if (IsNullPosition()) {
    return ax::mojom::Role::kUnknown;
  }
  return GetAnchor()->GetRole();
}

template <class AXPositionType, class AXNodeType>
AXTextAttributes AXPosition<AXPositionType, AXNodeType>::GetTextAttributes()
    const {
  // Check either the current anchor or its parent for text attributes.
  AXTextAttributes current_anchor_text_attributes =
      !IsNullPosition() ? GetAnchor()->GetTextAttributes() : AXTextAttributes();
  if (current_anchor_text_attributes.IsUnset()) {
    AXPositionInstance parent_position = AsTreePosition()->CreateParentPosition(
        ax::mojom::MoveDirection::kBackward);
    if (!parent_position->IsNullPosition()) {
      return parent_position->GetAnchor()->GetTextAttributes();
    }
  }
  return current_anchor_text_attributes;
}

template <class AXPositionType, class AXNodeType>
AXPosition<AXPositionType, AXNodeType>::AXPosition()
    : tree_id_(AXTreeIDUnknown()),
      anchor_id_(kInvalidAXNodeID),
      child_index_(INVALID_INDEX),
      text_offset_(INVALID_OFFSET) {}

template <class AXPositionType, class AXNodeType>
AXPosition<AXPositionType, AXNodeType>::AXPosition(const AXPosition& other)
    : kind_(other.kind_),
      tree_id_(other.tree_id_),
      anchor_id_(other.anchor_id_),
      child_index_(other.child_index_),
      text_offset_(other.text_offset_),
      affinity_(other.affinity_) {}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::AnchorTextOffsetInParent() const {
  if (IsNullPosition()) {
    return INVALID_OFFSET;
  }

  // Calculate how much text there is to the left of this anchor.
  //
  // Work with a tree position so as not to incur any performance hit for
  // calculating the corresponding text offset in the parent anchor on
  // platforms that do not use an "object replacement character" to represent
  // child nodes.
  //
  // Ignored positions are not visible to platform APIs. As a result, their
  // text content or hypertext does not appear in their parent node, but the
  // text of their unignored children does. (See `AXNode::GetHypertext()` for
  // the meaning of "hypertext" in this context.
  AXPositionInstance tree_position =
      CreatePositionAtStartOfAnchor()->AsTreePosition();
  CHECK(!tree_position->IsNullPosition(), base::NotFatalUntil::M163);
  AXPositionInstance parent_position =
      tree_position->CreateParentPosition(ax::mojom::MoveDirection::kBackward);
  if (parent_position->IsNullPosition()) {
    return 0;  // There is only a single root node.
  }

  int offset_in_parent = 0;
  for (int i = 0; i < parent_position->child_index(); ++i) {
    AXPositionInstance child = parent_position->CreateChildPositionAt(i);
    // TODO(crbug.com/585314230): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK(!child->IsNullPosition());
    offset_in_parent += child->MaxTextOffsetInParent();
  }
  return offset_in_parent;
}

template <class AXPositionType, class AXNodeType>
std::unique_ptr<base::i18n::BreakIterator>
AXPosition<AXPositionType, AXNodeType>::GetGraphemeIterator() const {
  if (!IsLeafTextPosition()) {
    return {};
  }

  // TODO(nektar): Remove member variable `name_` once hypertext has been
  // migrated to AXNode. Currently, hypertext in AXNode gets updated every
  // time the `AXNode::GetHypertext()` method is called which erroniously
  // invalidates this AXPosition.
  name_ = GetText();
  auto grapheme_iterator = std::make_unique<base::i18n::BreakIterator>(
      name_, base::i18n::BreakIterator::BREAK_CHARACTER);
  if (!grapheme_iterator->Init()) {
    return {};
  }
  return grapheme_iterator;
}

template <class AXPositionType, class AXNodeType>
void AXPosition<AXPositionType, AXNodeType>::InitializeWithoutValidation(
    AXPositionKind kind,
    AXTreeID tree_id,
    AXNodeID anchor_id,
    int child_index,
    int text_offset,
    ax::mojom::TextAffinity affinity) {
  kind_ = kind;
  tree_id_ = tree_id;
  anchor_id_ = anchor_id;
  child_index_ = child_index;
  text_offset_ = text_offset;
  affinity_ = affinity;

  if (!IsValid()) {
    // Reset to the null position.
    kind_ = AXPositionKind::NULL_POSITION;
    tree_id_ = AXTreeIDUnknown();
    anchor_id_ = kInvalidAXNodeID;
    child_index_ = INVALID_INDEX;
    text_offset_ = INVALID_OFFSET;
    affinity_ = ax::mojom::TextAffinity::kDownstream;
  }
}

template <class AXPositionType, class AXNodeType>
void AXPosition<AXPositionType, AXNodeType>::Initialize(
    AXPositionKind kind,
    AXTreeID tree_id,
    AXNodeID anchor_id,
    int child_index,
    int text_offset,
    ax::mojom::TextAffinity affinity) {
  kind_ = kind;
  tree_id_ = tree_id;
  anchor_id_ = anchor_id;
  child_index_ = child_index;
  text_offset_ = text_offset;
  affinity_ = affinity;

  // TODO(accessibility) Consider using WeakPtr<AXTree> instead of an
  // AXTreeID, which would be both faster and easier to use in combination
  // with AXTreeSnapshotter, which does not use AXTreeManager to cache
  // AXTreeIDs in a map.
  SANITIZER_CHECK(GetManager() || kind_ == AXPositionKind::NULL_POSITION)
      << "Tree manager required, tree_id = " << tree_id.ToString()
      << "  is unknown = " << (tree_id == AXTreeIDUnknown());
  SANITIZER_CHECK(GetAnchor() || kind_ == AXPositionKind::NULL_POSITION)
      << "Creating a position without an anchor is disallowed:\n"
      << ToDebugString();

  // TODO(crbug.com/40885940) Remove this line and let the below IsValid()
  // assertion get triggered instead. We shouldn't be creating test positions
  // with offsets that are too large. This seems to occur when the anchor node
  // is ignored, and leads to a number of failing tests.
  // Comment this line out as a known performance culprit (also see
  // crbug.com/1401591).
  // SnapToMaxTextOffsetIfBeyond();

#if defined(AX_EXTRA_MAC_NODES)
  // Temporary hack to constrain child index when extra mac nodes are present.
  // TODO(accessibility) Remove this hack that works around the fact that Mac
  // can set a selection on extra mac nodes, which looks invalid because the
  // child index is larger than AnchorChildCount(), which does not account
  // for them. We need to get a child count that includes extra mac nodes,
  // similar to how BrowserAccessibility::PlatformChildCount() does.
  if (!IsValid() && IsTreePosition() && IsTableLike(GetAnchor()->GetRole()) &&
      child_index > AnchorChildCount()) {
    child_index_ = AnchorChildCount();
  }
#endif

  // TODO(crbug.com/40885940) see TODO above.
  // Also look for the failures in
  // AXPositionTest.AsLeafTextPositionBeforeCharacterIncludingGeneratedNewlines,
  // AXPlatformNodeTextRangeProviderTest.TestNormalizeTextRangeForceSameAnchorOnDegenerateRange.
  // SANITIZER_CHECK(IsValid()) << "Creating invalid positions is
  // disallowed:\n"
  //                            << ToDebugString();
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::AnchorChildCount() const {
  if (!GetAnchor()) {
    return 0;
  }
  return static_cast<int>(GetAnchor()->GetChildCountCrossingTreeBoundary());
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::AnchorUnignoredChildCount() const {
  if (!GetAnchor()) {
    return 0;
  }
  return static_cast<int>(
      GetAnchor()->GetUnignoredChildCountCrossingTreeBoundary());
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::AnchorIndexInParent() const {
  // If this is the root tree, the index in parent will be 0.
  return GetAnchor() ? static_cast<int>(GetAnchor()->GetIndexInParent())
                     : INVALID_INDEX;
}

template <class AXPositionType, class AXNodeType>
base::stack<AXNode*>
AXPosition<AXPositionType, AXNodeType>::GetAncestorAnchors() const {
  if (!GetAnchor()) {
    return base::stack<AXNode*>();
  }
  return GetAnchor()->GetAncestorsCrossingTreeBoundaryAsStack();
}

template <class AXPositionType, class AXNodeType>
AXNode* AXPosition<AXPositionType, AXNodeType>::GetLowestUnignoredAncestor()
    const {
  if (!GetAnchor()) {
    return nullptr;
  }
  return GetAnchor()->GetLowestPlatformAncestor();
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::MaxTextOffsetInParent() const {
  if (IsNullPosition()) {
    return 0;
  }

  // Ignored anchors are not visible to platform APIs. As a result, their
  // text content or hypertext does not appear in their parent node, but the
  // text of their unignored children does, if any. (See
  // `AXNode::GetHypertext()` for the meaning of "hypertext" in this context.
  if (!GetAnchor()->IsIgnored()) {
    if (IsEmbeddedObjectInParent()) {
      return AXNode::kEmbeddedObjectCharacterLengthUTF16;
    }
  } else {
    // Ignored leaf (text) nodes might contain text content or hypertext, but
    // it should not be exposed in their parent.
    if (!AnchorUnignoredChildCount()) {
      return 0;
    }
  }
  return MaxTextOffset();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsEmbeddedObjectInParent() const {
  switch (g_ax_embedded_object_behavior) {
    case AXEmbeddedObjectBehavior::kSuppressCharacter:
      return false;
    case AXEmbeddedObjectBehavior::kExposeCharacterForHypertext:
      // We expose an "object replacement character" for all nodes except:
      // A) Textual nodes, such as static text, inline text boxes and line
      // breaks, and B) Nodes that are invisible to platform APIs.
      //
      // In the first case, textual nodes cannot be represented by an "object
      // replacement character" in the hypertext of their unignored parents,
      // because we want to maintain compatibility with how Firefox exposes
      // text in IAccessibleText. In the second case, ignored nodes and nodes
      // that are descendants of platform leaves should maintain the actual
      // text of all their static text descendants, otherwise there would be
      // loss of information while traversing the accessibility tree upwards.
      // An example of a platform leaf is an <input> text field, because all
      // of the accessibility subtree inside the text field is hidden from
      // platform APIs. An example of how an ignored node can affect the
      // hypertext of an unignored ancestor is shown below:
      // ++kTextField "Hello"
      // ++++kGenericContainer ignored "Hello"
      // ++++++kStaticText "Hello"
      // ++++++++kInlineTextBox "Hello"
      // The generic container, even though it is ignored, should nevertheless
      // maintain the text of its static text child and not use an "object
      // replacement character". Otherwise, the value of the text field would
      // be wrong.
      //
      // Please note that there is one more method that controls whether an
      // "object replacement character" would be exposed. See
      // `AXPosition::IsInUnignoredEmptyObject()`.
      return !IsNullPosition() && !GetAnchor()->IsIgnored() &&
             !GetAnchor()->IsText() && !GetAnchor()->IsChildOfLeaf();
    case AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent:
      return !IsNullPosition() && !GetAnchor()->IsIgnored() &&
             GetAnchor()->IsLeaf() && IsInUnignoredEmptyObject();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsInLineBreakingObject() const {
  if (IsNullPosition()) {
    return false;
  }
  return GetAnchor()->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject);
}

template <class AXPositionType, class AXNodeType>
ax::mojom::Role AXPosition<AXPositionType, AXNodeType>::GetAnchorRole() const {
  if (IsNullPosition()) {
    return ax::mojom::Role::kUnknown;
  }
  return GetRole(GetAnchor());
}

template <class AXPositionType, class AXNodeType>
ax::mojom::Role AXPosition<AXPositionType, AXNodeType>::GetRole(
    AXNode* node) const {
  return node->GetRole();
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetWordStartOffsets() const {
  if (IsNullPosition()) {
    return {};
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  // An embedded object replacement character is exposed in a node's text
  // representation when a control, such as a text field, is empty. Since the
  // control has no text, no word start offsets are present in the
  // `ax::mojom::IntListAttribute::kWordStarts` attribute, so we need to
  // special case them here.
  //
  // For the kUIAExposeCharacterForHypertext case, we only want to return a
  // vector with {0} if the empty object does not have an author specified
  // name that we are exposing.
  if (IsInUnignoredEmptyObject() &&
      (g_ax_embedded_object_behavior ==
           AXEmbeddedObjectBehavior::kExposeCharacterForHypertext ||
       (g_ax_embedded_object_behavior ==
            AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent &&
        !EmptyObjectShouldProvideNameFromAttribute()))) {
    static constexpr int32_t kEmbeddedWordStarts[] = {0};
    return kEmbeddedWordStarts;
  }

  return GetAnchor()->GetIntListAttribute(
      ax::mojom::IntListAttribute::kWordStarts);
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetWordEndOffsets() const {
  if (IsNullPosition()) {
    return {};
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  // An embedded object replacement character is exposed in a node's text
  // representation when a control, such as a text field, is empty. Since the
  // control has no text, no word end offsets are present in the
  // `ax::mojom::IntListAttribute::kWordEnds` attribute, so we need to special
  // case them here.
  //
  // Since the whole text exposed inside of an embedded object is of
  // length 1 (the embedded object replacement character), the word end offset
  // is positioned at 1. Because we want to treat embedded object replacement
  // characters as ordinary characters, it wouldn't be consistent to assume
  // they have no length and return 0 instead of 1.
  if (IsInUnignoredEmptyObject() &&
      (g_ax_embedded_object_behavior ==
           AXEmbeddedObjectBehavior::kExposeCharacterForHypertext ||
       (g_ax_embedded_object_behavior ==
            AXEmbeddedObjectBehavior::kUIAExposeCharacterForTextContent &&
        !EmptyObjectShouldProvideNameFromAttribute()))) {
    static constexpr int32_t kEmbeddedWordEnds[] = {1};
    return kEmbeddedWordEnds;
  }

  return GetAnchor()->GetIntListAttribute(
      ax::mojom::IntListAttribute::kWordEnds);
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetFormatStartOffsets() const
    LIFETIME_BOUND {
  if (IsNullPosition()) {
    return {};
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  // Format is almost always consistent throughout any node -- the only
  // exceptions are inline text boxes with CSS highlights or spelling/grammar
  // markers. Therefore, unless the node is an inline text box with such
  // markers, we can assume the node's format starts only at index 0.
  static constexpr int32_t kDefaultFormatStarts[] = {0};

  if (GetAnchor()->GetRole() != ax::mojom::Role::kInlineTextBox) {
    return kDefaultFormatStarts;
  }

  AXNode* parent = GetAnchor()->GetUnignoredParent();
  if (!parent) {
    return kDefaultFormatStarts;
  }

  base::span<const int32_t> marker_types =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);

  // If there are no markers, there are no format boundaries to add.
  if (marker_types.empty()) {
    return kDefaultFormatStarts;
  }

  base::span<const int32_t> highlight_types =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kHighlightTypes);

  // highlight_types may be empty for regular spelling/grammar markers.
  const bool has_highlight_types = !highlight_types.empty();
  if (has_highlight_types) {
    CHECK_EQ(marker_types.size(), highlight_types.size());
  }

  base::span<const int> marker_starts =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
  base::span<const int> marker_ends =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

  CHECK_EQ(marker_types.size(), marker_starts.size());
  CHECK_EQ(marker_types.size(), marker_ends.size());

  // Compute the InlineTextBox's start offset within the parent's text.
  // When text wraps, multiple InlineTextBoxes share the same parent, each
  // covering a different range. Marker offsets are parent-relative, so we
  // must clip them to this box's range and convert to box-relative offsets.
  int box_start = ComputeTextStartOfChildInParent(GetAnchor(), parent);
  int text_length = GetAnchor()->GetTextContentLengthUTF16();
  int box_end = box_start + text_length;

  // Store in member variable to back the returned span.
  cached_format_start_offsets_.clear();
  cached_format_start_offsets_.push_back(0);

  for (size_t i = 0; i < marker_types.size(); ++i) {
    ax::mojom::MarkerType marker_type =
        static_cast<ax::mojom::MarkerType>(marker_types[i]);
    // Check for regular spelling/grammar markers or CSS highlight-based ones.
    bool is_spelling_or_grammar =
        marker_type == ax::mojom::MarkerType::kSpelling ||
        marker_type == ax::mojom::MarkerType::kGrammar;
    if (!is_spelling_or_grammar && has_highlight_types) {
      is_spelling_or_grammar = HasSpellingOrGrammarErrorHighlight(
          marker_type,
          static_cast<ax::mojom::HighlightType>(highlight_types[i]));
    }
    if (!is_spelling_or_grammar) {
      continue;
    }

    // Skip markers that don't overlap with this InlineTextBox's range.
    if (marker_ends[i] <= box_start || marker_starts[i] >= box_end) {
      continue;
    }

    // Clip marker offsets to the box range and convert to box-relative.
    int local_start = std::max(marker_starts[i], box_start) - box_start;
    int local_end = std::min(marker_ends[i], box_end) - box_start;

    if (local_start != 0) {  // 0 is already added
      cached_format_start_offsets_.push_back(local_start);
    }
    // Add marker_end as a format start if there's text after the marker.
    if (local_end < text_length) {
      cached_format_start_offsets_.push_back(local_end);
    }
  }

  return cached_format_start_offsets_;
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetFormatEndOffsets() const
    LIFETIME_BOUND {
  if (IsNullPosition()) {
    return {};
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  int text_length = GetAnchor()->GetTextContentLengthUTF16();

  // Format is almost always consistent throughout any node -- the only
  // exceptions are inline text boxes with CSS highlights or spelling/grammar
  // markers. Therefore, unless the node is an inline text box with such
  // markers, we can assume the node's format ends only at the text length.
  if (GetAnchor()->GetRole() != ax::mojom::Role::kInlineTextBox) {
    cached_format_end_offsets_ = {text_length};
    return cached_format_end_offsets_;
  }

  AXNode* parent = GetAnchor()->GetUnignoredParent();
  if (!parent) {
    cached_format_end_offsets_ = {text_length};
    return cached_format_end_offsets_;
  }

  base::span<const int32_t> marker_types =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);

  // If there are no markers, there are no format boundaries to add.
  if (marker_types.empty()) {
    cached_format_end_offsets_ = {text_length};
    return cached_format_end_offsets_;
  }

  base::span<const int32_t> highlight_types =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kHighlightTypes);

  // highlight_types may be empty for regular spelling/grammar markers.
  const bool has_highlight_types = !highlight_types.empty();
  if (has_highlight_types) {
    CHECK_EQ(marker_types.size(), highlight_types.size());
  }

  base::span<const int> marker_starts =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
  base::span<const int> marker_ends =
      parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

  CHECK_EQ(marker_types.size(), marker_starts.size());
  CHECK_EQ(marker_types.size(), marker_ends.size());

  // Compute the InlineTextBox's start offset within the parent's text.
  int box_start = ComputeTextStartOfChildInParent(GetAnchor(), parent);
  int box_end = box_start + text_length;

  // Store in member variable to back the returned span.
  cached_format_end_offsets_.clear();
  for (size_t i = 0; i < marker_types.size(); ++i) {
    ax::mojom::MarkerType marker_type =
        static_cast<ax::mojom::MarkerType>(marker_types[i]);
    // Check for regular spelling/grammar markers or CSS highlight-based ones.
    bool is_spelling_or_grammar =
        marker_type == ax::mojom::MarkerType::kSpelling ||
        marker_type == ax::mojom::MarkerType::kGrammar;
    if (!is_spelling_or_grammar && has_highlight_types) {
      is_spelling_or_grammar = HasSpellingOrGrammarErrorHighlight(
          marker_type,
          static_cast<ax::mojom::HighlightType>(highlight_types[i]));
    }
    if (!is_spelling_or_grammar) {
      continue;
    }

    // Skip markers that don't overlap with this InlineTextBox's range.
    if (marker_ends[i] <= box_start || marker_starts[i] >= box_end) {
      continue;
    }

    // Clip marker offsets to the box range and convert to box-relative.
    int local_start = std::max(marker_starts[i], box_start) - box_start;
    int local_end = std::min(marker_ends[i], box_end) - box_start;

    if (local_start > 0) {
      cached_format_end_offsets_.push_back(local_start);
    }
    cached_format_end_offsets_.push_back(local_end);
  }

  if (cached_format_end_offsets_.empty() ||
      cached_format_end_offsets_.back() != text_length) {
    cached_format_end_offsets_.push_back(text_length);
  }

  return cached_format_end_offsets_;
}

template <class AXPositionType, class AXNodeType>
int AXPosition<AXPositionType, AXNodeType>::ComputeTextStartOfChildInParent(
    const AXNode* child,
    const AXNode* parent) {
  CHECK(child, base::NotFatalUntil::M163);
  CHECK(parent, base::NotFatalUntil::M163);
  int offset = 0;
  for (size_t c = 0; c < parent->GetChildCount(); ++c) {
    if (parent->GetChildAtIndex(c) == child) {
      break;
    }
    offset += parent->GetChildAtIndex(c)->GetTextContentLengthUTF16();
  }
  return offset;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::HasSpellingOrGrammarErrorHighlight(
    ax::mojom::MarkerType marker_type,
    ax::mojom::HighlightType highlight_type) {
  return marker_type == ax::mojom::MarkerType::kHighlight &&
         (highlight_type == ax::mojom::HighlightType::kSpellingError ||
          highlight_type == ax::mojom::HighlightType::kGrammarError);
}

template <class AXPositionType, class AXNodeType>
AXNodeID AXPosition<AXPositionType, AXNodeType>::GetNextOnLineID() const {
  if (IsNullPosition()) {
    return kInvalidAXNodeID;
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  if (GetAnchor()->HasIntAttribute(ax::mojom::IntAttribute::kNextOnLineId)) {
    return static_cast<AXNodeID>(
        GetAnchor()->GetIntAttribute(ax::mojom::IntAttribute::kNextOnLineId));
  }
  AXNode* parent = GetAnchor()->GetUnignoredParent();

  if (!parent) {
    return kInvalidAXNodeID;
  }

  // We should not need to bubble up to find the NextOnLine if we are not
  // in an InlineTextBox, because the only cases where the relevant NextOnLine
  // information is stored in the parent is in cases where we have text inside
  // inline-block elements.
  //
  // We only want to bubble up to the parent to find the nextOnLine
  // if we are in a leaf that is a last child.
  // This is because if we have a structure where there are multiple
  // InlineTextBox children that are in different lines, and the parent's
  // NextOnLine only applies to the last child.
  if (GetAnchor()->GetRole() != ax::mojom::Role::kInlineTextBox ||
      parent->GetLastUnignoredChild() != GetAnchor()) {
    return kInvalidAXNodeID;
  }

  while (parent &&
         !parent->HasIntAttribute(ax::mojom::IntAttribute::kNextOnLineId)) {
    parent = parent->GetUnignoredParent();
  }

  if (parent) {
    return static_cast<AXNodeID>(
        parent->GetIntAttribute(ax::mojom::IntAttribute::kNextOnLineId));
  }
  return kInvalidAXNodeID;
}

template <class AXPositionType, class AXNodeType>
AXNodeID AXPosition<AXPositionType, AXNodeType>::GetPreviousOnLineID() const {
  if (IsNullPosition()) {
    return kInvalidAXNodeID;
  }
  CHECK(GetAnchor(), base::NotFatalUntil::M163);

  if (GetAnchor()->HasIntAttribute(
          ax::mojom::IntAttribute::kPreviousOnLineId)) {
    return static_cast<AXNodeID>(GetAnchor()->GetIntAttribute(
        ax::mojom::IntAttribute::kPreviousOnLineId));
  }
  AXNode* parent = GetAnchor()->GetUnignoredParent();

  if (!parent) {
    return kInvalidAXNodeID;
  }

  // We should not need to bubble up to find the PreviousOnLine if we are not
  // in an InlineTextBox, because the only cases where the relevant
  // PreviousOnLine information is stored in the parent is in cases where we
  // have text inside inline-block elements.
  //
  // We have some expectations that
  // line break elements are not expected to have a previous on line element.
  //
  // We only want to bubble up to the parent to find the previousOnLine
  // if we are in a leaf that is a first child.
  // This is because if we have a structure where there are multiple
  // InlineTextBox children that are in different lines, and the parent's
  // PreviousOnLine only applies to the first child.
  if (GetAnchor()->GetRole() != ax::mojom::Role::kInlineTextBox ||
      parent->GetRole() == ax::mojom::Role::kLineBreak ||
      parent->GetFirstUnignoredChild() != GetAnchor()) {
    return kInvalidAXNodeID;
  }

  while (parent &&
         !parent->HasIntAttribute(ax::mojom::IntAttribute::kPreviousOnLineId)) {
    parent = parent->GetUnignoredParent();
  }

  if (parent) {
    return static_cast<AXNodeID>(
        parent->GetIntAttribute(ax::mojom::IntAttribute::kPreviousOnLineId));
  }
  return kInvalidAXNodeID;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfTextSpan() const {
  if (GetAnchorRole() != ax::mojom::Role::kInlineTextBox || !AtEndOfAnchor()) {
    return false;
  }

  // We are at the end of text span if |this| position has
  // role::kInlineTextBox, the parent of |this| has role::kStaticText, and the
  // anchor node of |this| is the last child of its parent's children.
  const bool is_last_child =
      AnchorIndexInParent() == (GetAnchorSiblingCount() - 1);

  CHECK(GetAnchor(), base::NotFatalUntil::M163);
  return is_last_child &&
         GetRole(GetAnchor()->GetParentCrossingTreeBoundary()) ==
             ax::mojom::Role::kStaticText;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextAnchorPosition(
    const AbortMovePredicate& abort_predicate) const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance current_position = AsTreePosition();
  CHECK(!current_position->IsNullPosition(), base::NotFatalUntil::M163);

  if (!IsLeaf()) {
    const int child_index = current_position->child_index_;
    if (child_index < current_position->AnchorChildCount()) {
      AXPositionInstance child_position =
          current_position->CreateChildPositionAt(child_index);

      if (abort_predicate.Run(*current_position, *child_position,
                              AXMoveType::kDescendant,
                              AXMoveDirection::kNextInTree)) {
        return CreateNullPosition();
      }
      return child_position;
    }
  }

  AXPositionInstance parent_position = current_position->CreateParentPosition();

  // Get the next sibling if it exists, otherwise move up the AXTree to the
  // lowest next sibling of this position's ancestors.
  while (!parent_position->IsNullPosition()) {
    const int index_in_parent = current_position->AnchorIndexInParent();
    if (index_in_parent + 1 < parent_position->AnchorChildCount()) {
      AXPositionInstance next_sibling =
          parent_position->CreateChildPositionAt(index_in_parent + 1);
      // TODO(crbug.com/582685981): CHECK-exclusion: Convert to a CHECK once
      // we are confident it won't be triggered.
      DCHECK(!next_sibling->IsNullPosition());

      if (abort_predicate.Run(*current_position, *next_sibling,
                              AXMoveType::kSibling,
                              AXMoveDirection::kNextInTree)) {
        return CreateNullPosition();
      }
      return next_sibling;
    }

    if (abort_predicate.Run(*current_position, *parent_position,
                            AXMoveType::kAncestor,
                            AXMoveDirection::kNextInTree)) {
      return CreateNullPosition();
    }

    current_position = std::move(parent_position);
    parent_position = current_position->CreateParentPosition();
  }
  return CreateNullPosition();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousAnchorPosition(
    const AbortMovePredicate& abort_predicate) const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance current_position = AsTreePosition();
  CHECK(!current_position->IsNullPosition(), base::NotFatalUntil::M163);

  AXPositionInstance parent_position = current_position->CreateParentPosition();
  if (parent_position->IsNullPosition()) {
    return parent_position;
  }

  // If there is no previous sibling, or the parent itself is a leaf, move up
  // to the parent. The parent can be a leaf if we start with a tree position
  // that is a descendant of a node that is an empty control represented by an
  // "object replacement character" (see `IsInUnignoredEmptyObject()`).
  const int index_in_parent = current_position->AnchorIndexInParent();
  if (index_in_parent <= 0 || parent_position->IsLeaf()) {
    if (abort_predicate.Run(*current_position, *parent_position,
                            AXMoveType::kAncestor,
                            AXMoveDirection::kPreviousInTree)) {
      return CreateNullPosition();
    }
    return parent_position;
  }

  // Get the previous sibling's deepest last child.
  AXPositionInstance rightmost_leaf =
      parent_position->CreateChildPositionAt(index_in_parent - 1);
  CHECK(!rightmost_leaf->IsNullPosition(), base::NotFatalUntil::M163);

  if (abort_predicate.Run(*current_position, *rightmost_leaf,
                          AXMoveType::kSibling,
                          AXMoveDirection::kPreviousInTree)) {
    return CreateNullPosition();
  }

  CHECK(!rightmost_leaf->IsNullPosition());
  while (!rightmost_leaf->IsLeaf()) {
    parent_position = std::move(rightmost_leaf);
    rightmost_leaf = parent_position->CreateChildPositionAt(
        parent_position->AnchorChildCount() - 1);
    CHECK(!rightmost_leaf->IsNullPosition(), base::NotFatalUntil::M163);

    if (abort_predicate.Run(*parent_position, *rightmost_leaf,
                            AXMoveType::kDescendant,
                            AXMoveDirection::kPreviousInTree)) {
      return CreateNullPosition();
    }
    CHECK(!rightmost_leaf->IsNullPosition());
  }
  return rightmost_leaf;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLeafTextPosition(
    const AbortMovePredicate& abort_predicate) const {
  // If this is an ancestor text position, resolve to its leaf text position.
  if (IsTextPosition() && !IsLeaf()) {
    return AsLeafTextPosition();
  }

  AXPositionInstance next_leaf = CreateNextAnchorPosition(abort_predicate);
  while (!next_leaf->IsNullPosition() && !next_leaf->IsLeaf()) {
    next_leaf = next_leaf->CreateNextAnchorPosition(abort_predicate);
  }

  CHECK(next_leaf, base::NotFatalUntil::M163);
  return next_leaf->AsLeafTextPosition();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLeafTextPosition(
    const AbortMovePredicate& abort_predicate) const {
  // If this is an ancestor text position, resolve to its leaf text position.
  if (IsTextPosition() && !IsLeaf()) {
    return AsLeafTextPosition();
  }

  AXPositionInstance previous_leaf =
      CreatePreviousAnchorPosition(abort_predicate);
  while (!previous_leaf->IsNullPosition() && !previous_leaf->IsLeaf()) {
    previous_leaf =
        previous_leaf->CreatePreviousAnchorPosition(abort_predicate);
  }

  CHECK(previous_leaf, base::NotFatalUntil::M163);
  return previous_leaf->AsLeafTextPosition();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateNextLeafTreePosition(
    const AbortMovePredicate& abort_predicate) const {
  AXPositionInstance next_leaf =
      AsTreePosition()->CreateNextAnchorPosition(abort_predicate);
  while (!next_leaf->IsNullPosition() && !next_leaf->IsLeaf()) {
    next_leaf = next_leaf->CreateNextAnchorPosition(abort_predicate);
  }

  CHECK(next_leaf, base::NotFatalUntil::M163);
  return next_leaf;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePreviousLeafTreePosition(
    const AbortMovePredicate& abort_predicate) const {
  AXPositionInstance previous_leaf =
      AsTreePosition()->CreatePreviousAnchorPosition(abort_predicate);
  while (!previous_leaf->IsNullPosition() && !previous_leaf->IsLeaf()) {
    previous_leaf =
        previous_leaf->CreatePreviousAnchorPosition(abort_predicate);
  }

  CHECK(previous_leaf, base::NotFatalUntil::M163);
  return previous_leaf;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfPagePredicate(
    const AXPositionInstance& position) {
  // If a page boundary is ignored, then it should not be exposed to assistive
  // software.
  return !position->IsIgnored() && position->AtStartOfPage();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfPagePredicate(
    const AXPositionInstance& position) {
  // If a page boundary is ignored, then it should not be exposed to assistive
  // software.
  return !position->IsIgnored() && position->AtEndOfPage();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfParagraphPredicate(
    const AXPositionInstance& position) {
  // Sometimes, nodes that are used to signify paragraph boundaries are
  // ignored, e.g. <div aria-hidden="true"></div>". We make the design
  // decision to expose such boundaries to assistive software. Their
  // associated ignored nodes are still not exposed. This ensures that
  // navigation keys in text fields, such as Ctrl+Up/Down, will behave the
  // same way as related screen reader commands.
  return position->AtStartOfParagraph();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::
    AtStartOfParagraphExcludingEmptyParagraphsPredicate(
        const AXPositionInstance& position) {
  // For UI Automation, empty lines after a paragraph should be merged into
  // the preceding paragraph.
  //
  // See
  // https://docs.microsoft.com/en-us/windows/win32/winauto/uiauto-uiautomationtextunits#paragraph
  const bool is_empty_paragraph =
      position->IsPointingToLineBreak() ||
      (position->IsInLineBreakingObject() &&
       (position->GetAnchor()->IsEmptyLeaf() || position->GetText().empty()));
  return !is_empty_paragraph && AtStartOfParagraphPredicate(position);
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfParagraphPredicate(
    const AXPositionInstance& position) {
  // Sometimes, nodes that are used to signify paragraph boundaries are
  // ignored, e.g. <div aria-hidden="true"></div>". We make the design
  // decision to expose such boundaries to assistive software. Their
  // associated ignored nodes are still not exposed. This ensures that
  // navigation keys in text fields, such as Ctrl+Up/Down, will behave the
  // same way as related screen reader commands.
  return position->AtEndOfParagraph();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfLinePredicate(
    const AXPositionInstance& position) {
  // Sometimes, nodes that are used to signify line boundaries are ignored,
  // e.g. <span contenteditable="false"> <br role="presentation"></span> which
  // is used to make a hard line break appear as a soft one. We make the
  // design decision to expose such boundaries to assistive software. Their
  // associated ignored nodes are still not exposed.
  return position->AtStartOfLine();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfLinePredicate(
    const AXPositionInstance& position) {
  // Sometimes, nodes that are used to signify line boundaries are ignored,
  // e.g. <span contenteditable="false"> <br role="presentation"></span> which
  // is used to make a hard line break appear as a soft one. We make the
  // design decision to expose such boundaries to assistive software. Their
  // associated ignored nodes are still not exposed.
  return position->AtEndOfLine();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfSentencePredicate(
    const AXPositionInstance& position) {
  // Sentence boundaries should be at specific text offsets that are "visible"
  // to assistive software, hence not ignored. Ignored nodes are often used
  // for additional layout information, such as line and paragraph boundaries.
  // Their text is not currently processed.
  return !position->IsIgnored() && position->AtStartOfSentence();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfSentencePredicate(
    const AXPositionInstance& position) {
  // Sentence boundaries should be at specific text offsets that are "visible"
  // to assistive software, hence not ignored. Ignored nodes are often used
  // for additional layout information, such as line and paragraph boundaries.
  // Their text is not currently processed.
  return !position->IsIgnored() && position->AtEndOfSentence();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfFormatPredicate(
    const AXPositionInstance& position) {
  return position->AtStartOfFormat();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfFormatPredicate(
    const AXPositionInstance& position) {
  return position->AtEndOfFormat();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtStartOfWordPredicate(
    const AXPositionInstance& position) {
  // Word boundaries should be at specific text offsets that are "visible" to
  // assistive software, hence not ignored. Ignored nodes are often used for
  // additional layout information, such as line and paragraph boundaries.
  // Their text is not currently processed.
  return !position->IsIgnored() && position->AtStartOfWord();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AtEndOfWordPredicate(
    const AXPositionInstance& position) {
  // Word boundaries should be at specific text offsets that are "visible" to
  // assistive software, hence not ignored. Ignored nodes are often used for
  // additional layout information, such as line and paragraph boundaries.
  // Their text is not currently processed.
  return !position->IsIgnored() && position->AtEndOfWord();
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsMarkerCapableNode(
    const AXPosition& pos) {
  AXNode* anchor = pos.GetAnchor();
  if (!anchor) {
    return false;
  }
  return anchor->GetRole() == ax::mojom::Role::kInlineTextBox;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::
    IsOffsetInSpellingOrGrammarMarkerAt(const AXPosition& pos, int offset) {
  AXNode* anchor = pos.GetAnchor();
  if (!anchor) {
    return false;
  }

  if (anchor->GetRole() == ax::mojom::Role::kInlineTextBox) {
    AXNode* parent = anchor->GetUnignoredParent();
    if (!parent) {
      return false;
    }

    // Convert box-relative offset to parent-relative offset.
    int box_start = ComputeTextStartOfChildInParent(anchor, parent);
    int parent_offset = box_start + offset;

    base::span<const int32_t> marker_types =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
    base::span<const int> marker_starts =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
    base::span<const int> marker_ends =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

    for (size_t i = 0; i < marker_types.size(); ++i) {
      ax::mojom::MarkerType marker_type =
          static_cast<ax::mojom::MarkerType>(marker_types[i]);
      if (marker_type == ax::mojom::MarkerType::kSpelling ||
          marker_type == ax::mojom::MarkerType::kGrammar) {
        if (i < marker_starts.size() && i < marker_ends.size() &&
            parent_offset >= marker_starts[i] &&
            parent_offset < marker_ends[i]) {
          return true;
        }
      }
    }
    return false;
  }

  // For StaticText or other nodes, check if offset is in any marker range.
  base::span<const int32_t> marker_types =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
  base::span<const int> marker_starts =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
  base::span<const int> marker_ends =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

  for (size_t i = 0; i < marker_types.size(); ++i) {
    if (marker_types[i] ==
            static_cast<int32_t>(ax::mojom::MarkerType::kSpelling) ||
        marker_types[i] ==
            static_cast<int32_t>(ax::mojom::MarkerType::kGrammar)) {
      if (i < marker_starts.size() && i < marker_ends.size() &&
          offset >= marker_starts[i] && offset < marker_ends[i]) {
        return true;
      }
    }
  }
  return false;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::IsOffsetInSpellingOrGrammarMarker(
    const AXPosition& pos) {
  return IsOffsetInSpellingOrGrammarMarkerAt(pos, pos.text_offset());
}

template <class AXPositionType, class AXNodeType>
int32_t
AXPosition<AXPositionType, AXNodeType>::GetSpellingGrammarMarkerTypeAtOffset(
    const AXPosition& pos,
    int offset) {
  AXNode* anchor = pos.GetAnchor();
  if (!anchor) {
    return 0;
  }

  int32_t result = 0;

  if (anchor->GetRole() == ax::mojom::Role::kInlineTextBox) {
    AXNode* parent = anchor->GetUnignoredParent();
    if (!parent) {
      return 0;
    }

    // Convert box-relative offset to parent-relative offset.
    int box_start = 0;
    for (size_t c = 0; c < parent->GetChildCount(); ++c) {
      if (parent->GetChildAtIndex(c) == anchor) {
        break;
      }
      box_start += parent->GetChildAtIndex(c)->GetTextContentLengthUTF16();
    }
    int parent_offset = box_start + offset;

    base::span<const int32_t> marker_types =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
    base::span<const int> marker_starts =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
    base::span<const int> marker_ends =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

    for (size_t i = 0; i < marker_types.size(); ++i) {
      ax::mojom::MarkerType marker_type =
          static_cast<ax::mojom::MarkerType>(marker_types[i]);
      if (marker_type == ax::mojom::MarkerType::kSpelling ||
          marker_type == ax::mojom::MarkerType::kGrammar) {
        if (i < marker_starts.size() && i < marker_ends.size() &&
            parent_offset >= marker_starts[i] &&
            parent_offset < marker_ends[i]) {
          result |= marker_types[i];
        }
      }
    }
    return result;
  }

  // For other node types, check markers directly on the node.
  base::span<const int32_t> marker_types =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
  base::span<const int> marker_starts =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
  base::span<const int> marker_ends =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

  for (size_t i = 0; i < marker_types.size(); ++i) {
    ax::mojom::MarkerType marker_type =
        static_cast<ax::mojom::MarkerType>(marker_types[i]);
    if (marker_type == ax::mojom::MarkerType::kSpelling ||
        marker_type == ax::mojom::MarkerType::kGrammar) {
      if (i < marker_starts.size() && i < marker_ends.size() &&
          offset >= marker_starts[i] && offset < marker_ends[i]) {
        result |= marker_types[i];
      }
    }
  }
  return result;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::HasSpellingOrGrammarMarkers(
    const AXPosition& pos) {
  AXNode* anchor = pos.GetAnchor();
  if (!anchor) {
    return false;
  }

  // For InlineTextBox nodes, check if any markers overlap with this box's
  // character range, not just if the parent has any markers.
  if (anchor->GetRole() == ax::mojom::Role::kInlineTextBox) {
    AXNode* parent = anchor->GetUnignoredParent();
    if (!parent) {
      return false;
    }

    // Calculate this box's offset range within the parent.
    int box_start = 0;
    for (size_t c = 0; c < parent->GetChildCount(); ++c) {
      if (parent->GetChildAtIndex(c) == anchor) {
        break;
      }
      box_start += parent->GetChildAtIndex(c)->GetTextContentLengthUTF16();
    }
    int box_end = box_start + anchor->GetTextContentLengthUTF16();

    base::span<const int32_t> marker_types =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
    base::span<const int> marker_starts =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts);
    base::span<const int> marker_ends =
        parent->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

    for (size_t i = 0; i < marker_types.size(); ++i) {
      ax::mojom::MarkerType marker_type =
          static_cast<ax::mojom::MarkerType>(marker_types[i]);
      if (marker_type == ax::mojom::MarkerType::kSpelling ||
          marker_type == ax::mojom::MarkerType::kGrammar) {
        // Check if this marker overlaps with the box's range.
        if (i < marker_starts.size() && i < marker_ends.size() &&
            marker_ends[i] > box_start && marker_starts[i] < box_end) {
          return true;
        }
      }
    }
    return false;
  }

  // For StaticText or other nodes, check if they have any markers.
  base::span<const int32_t> marker_types =
      anchor->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
  for (int32_t type : marker_types) {
    if (type == static_cast<int32_t>(ax::mojom::MarkerType::kSpelling) ||
        type == static_cast<int32_t>(ax::mojom::MarkerType::kGrammar)) {
      return true;
    }
  }
  return false;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::DefaultAbortMovePredicate(
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  // Default behavior is to never abort.
  return false;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AbortMoveAtFormatBoundary(
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  if (move_from.IsNullPosition() || move_to.IsNullPosition() ||
      move_from.IsInUnignoredEmptyObject() ||
      move_to.IsInUnignoredEmptyObject()) {
    return true;
  }

  // Treat moving into or out of nodes with certain roles as a format break.
  ax::mojom::Role from_role = move_from.GetAnchorRole();
  ax::mojom::Role to_role = move_to.GetAnchorRole();
  if (from_role != to_role) {
    if (IsFormatBoundary(from_role) || IsFormatBoundary(to_role)) {
      return true;
    }
  }

  // Resolve both positions to their deepest leaf nodes (InlineTextBox).
  // These carry the actual visual formatting and spelling/grammar markers.
  auto from_leaf = move_from.AsLeafTreePosition();
  auto to_leaf = move_to.AsLeafTreePosition();

  // Check if visual text attributes differ between the leaf nodes.
  // This comparison excludes marker_types/highlight_types since those are
  // handled separately below.
  if (!from_leaf->GetTextAttributes().HasSameFormattingAs(
          to_leaf->GetTextAttributes())) {
    return true;
  }

  // Check if spelling/grammar markers differ at the boundary between the
  // two leaf nodes. Skip when both positions resolve to the same leaf
  // (e.g., going from InlineTextBox up to its parent StaticText) since
  // intra-node marker changes are handled by GetFormatStartOffsets.
  if (from_leaf->GetAnchor() != to_leaf->GetAnchor()) {
    int from_end = from_leaf->MaxTextOffset();
    int32_t from_markers = 0;
    if (from_end > 0) {
      from_markers =
          GetSpellingGrammarMarkerTypeAtOffset(*from_leaf, from_end - 1);
    }
    int32_t to_markers = GetSpellingGrammarMarkerTypeAtOffset(*to_leaf, 0);
    if (from_markers != to_markers) {
      return true;
    }
  }

  return false;
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::MoveCrossesLineBreakingObject(
    const ax::mojom::TextBoundary paragraph_boundary,
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  const AXPosition* proceeding_position = &move_from;
  const AXPosition* trailing_position = &move_to;
  switch (direction) {
    case AXMoveDirection::kNextInTree:
      break;
    case AXMoveDirection::kPreviousInTree:
      std::swap(proceeding_position, trailing_position);
      break;
  }

  switch (paragraph_boundary) {
    case ax::mojom::TextBoundary::kParagraphEnd: {
      const bool trailing_block = trailing_position->IsInLineBreakingObject();
      const bool trailing_line_break =
          trailing_position->IsPointingToLineBreak();
      return trailing_block || trailing_line_break;
    }
    case ax::mojom::TextBoundary::kParagraphStart: {
      // The trailing object does not need to be a block or a line break for
      // it to represent a start of a new paragraph.
      //
      // 1. Preceding block before "world" creates a paragraph start:
      // <div><p>hello</p>world</div>
      // 2. Preceding line break before "world" creates a paragraph start:
      // <div>Hello<br>world</div>
      const bool preceding_block =
          proceeding_position->IsInLineBreakingObject();
      const bool preceding_line_break =
          proceeding_position->IsPointingToLineBreak();
      return preceding_block || preceding_line_break;
    }
    default:
      NOTREACHED();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AbortMoveAtParagraphBoundary(
    const ax::mojom::TextBoundary paragraph_boundary,
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  if (move_from.IsNullPosition() || move_to.IsNullPosition() ||
      move_from.IsInUnignoredEmptyObject() ||
      move_to.IsInUnignoredEmptyObject()) {
    // We deliberately put empty objects, such as empty text fields, in their
    // own paragraph for easier navigation. Otherwise, they could easily be
    // missed by screen reader users.
    return true;
  }

  return MoveCrossesLineBreakingObject(paragraph_boundary, move_from, move_to,
                                       move_type, direction);
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AbortMoveAtPageBoundary(
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  if (move_from.IsNullPosition() || move_to.IsNullPosition()) {
    return true;
  }

  const bool move_from_break = move_from.GetAnchor()->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsPageBreakingObject);
  const bool move_to_break = move_to.GetAnchor()->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsPageBreakingObject);

  switch (move_type) {
    case AXMoveType::kAncestor:
      // For Ancestor moves, only abort when exiting a page break.
      // We don't care if the ancestor is a page break or not, since the
      // descendant is contained by it.
      return move_from_break;
    case AXMoveType::kDescendant:
      // For Descendant moves, only abort when entering a page break
      // descendant. We don't care if the ancestor is a page break  or not,
      // since the descendant is contained by it.
      return move_to_break;
    case AXMoveType::kSibling:
      // For Sibling moves, abort if both of the siblings are a page break,
      // because that would mean exiting and/or entering a page break.
      return move_from_break && move_to_break;
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AbortMoveAtRootBoundary(
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  // Positions are null when moving past the whole content, therefore the root
  // of a window-like container has certainly been crossed.
  if (move_from.IsNullPosition() || move_to.IsNullPosition()) {
    return true;
  }

  const ax::mojom::Role move_from_role = move_from.GetAnchorRole();
  const ax::mojom::Role move_to_role = move_to.GetAnchorRole();
  switch (move_type) {
    case AXMoveType::kAncestor:
      // For Ancestor moves, only abort when exiting an unignored window-like
      // container. We don't care if the ancestor is the root of a window-like
      // container or not, since the descendant is contained by it. However,
      // we do care if the ancestor is an iframe because a webpage should be
      // navigated as a single document together with all its iframes,
      // (out-of-process or otherwise).
      return IsRootLike(move_from_role) && !IsIframe(move_to_role) &&
             !move_from.IsIgnored();
    case AXMoveType::kDescendant:
      // For Descendant moves, only abort when entering an unignored
      // window-like container. We don't care if the ancestor is the root of a
      // window-like container or not, since the descendant is contained by
      // it. However, we do care if the ancestor is an iframe because a
      // webpage should be navigated as a single document together with all
      // its iframes, (out-of-process or otherwise).
      return IsRootLike(move_to_role) && !IsIframe(move_from_role) &&
             !move_to.IsIgnored();
    case AXMoveType::kSibling:
      // For Sibling moves, abort if both of the siblings are at the root of
      // unignored window-like containers because that would mean exiting
      // and/or entering a new window-like container. Iframes should not be
      // present in this case because an iframe should never contain more than
      // one kRootWebArea as its immediate child.
      return IsRootLike(move_from_role) && IsRootLike(move_to_role) &&
             !move_from.IsIgnored() && !move_to.IsIgnored();
  }
}

template <class AXPositionType, class AXNodeType>
bool AXPosition<AXPositionType, AXNodeType>::AbortMoveAtStartOfInlineBlock(
    const AXPosition& move_from,
    const AXPosition& move_to,
    const AXMoveType move_type,
    const AXMoveDirection direction) {
  if (move_from.IsNullPosition() || move_to.IsNullPosition()) {
    return true;
  }

  // These will only be available if AXMode has kHTML set.
  const bool move_from_is_inline_block =
      move_from.GetAnchor()->GetStringAttribute(
          ax::mojom::StringAttribute::kDisplay) == "inline-block";
  const bool move_to_is_inline_block =
      move_to.GetAnchor()->GetStringAttribute(
          ax::mojom::StringAttribute::kDisplay) == "inline-block";

  switch (direction) {
    case AXMoveDirection::kNextInTree:
      // When moving forward, break if we enter an inline block.
      return move_to_is_inline_block && (move_type == AXMoveType::kDescendant ||
                                         move_type == AXMoveType::kSibling);
    case AXMoveDirection::kPreviousInTree:
      // When moving backward, break if we exit an inline block.
      return move_from_is_inline_block && (move_type == AXMoveType::kAncestor ||
                                           move_type == AXMoveType::kSibling);
  }
  NOTREACHED();
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetSentenceStartOffsetsFunc(
    const AXPositionInstance& position) {
  if (position->IsNullPosition()) {
    return {};
  }
  CHECK(position->GetAnchor(), base::NotFatalUntil::M163);
  return position->GetAnchor()->GetIntListAttribute(
      ax::mojom::IntListAttribute::kSentenceStarts);
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetSentenceEndOffsetsFunc(
    const AXPositionInstance& position) {
  if (position->IsNullPosition()) {
    return {};
  }
  CHECK(position->GetAnchor(), base::NotFatalUntil::M163);
  return position->GetAnchor()->GetIntListAttribute(
      ax::mojom::IntListAttribute::kSentenceEnds);
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetWordStartOffsetsFunc(
    const AXPositionInstance& position) {
  return position->GetWordStartOffsets();
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetWordEndOffsetsFunc(
    const AXPositionInstance& position) {
  return position->GetWordEndOffsets();
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetFormatStartOffsetsFunc(
    const AXPositionInstance& position) {
  return position->GetFormatStartOffsets();
}

template <class AXPositionType, class AXNodeType>
base::span<const int32_t>
AXPosition<AXPositionType, AXNodeType>::GetFormatEndOffsetsFunc(
    const AXPositionInstance& position) {
  return position->GetFormatEndOffsets();
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateAXTreeRootAncestorPosition(
    ax::mojom::MoveDirection move_direction) const {
  if (IsNullPosition()) {
    return Clone();
  }

  AXPositionInstance root_position = Clone();
  while (!IsRootLike(root_position->GetAnchorRole())) {
    AXPositionInstance parent_position =
        root_position->CreateParentPosition(move_direction);
    if (parent_position->IsNullPosition()) {
      break;
    }
    root_position = std::move(parent_position);
  }

  return root_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateRootAncestorPosition(
    ax::mojom::MoveDirection move_direction) const {
  AXPositionInstance root_position =
      CreateAXTreeRootAncestorPosition(move_direction);
  AXPositionInstance web_root_position = CreateNullPosition();
  for (; !root_position->IsNullPosition();
       root_position =
           root_position->CreateAXTreeRootAncestorPosition(move_direction)) {
    // An "ax::mojom::Role::kRootWebArea" could also be present at the root of
    // iframes or embedded objects, so we need to check that for that specific
    // role the position is also at the top of the forest of accessibility
    // trees making up the webpage. Note that the forest of accessibility
    // trees would include Views and on Chrome OS the whole desktop, so in the
    // case of a web root, checking if the parent position is the null
    // position will not work.
    if (root_position->GetAnchorRole() != ax::mojom::Role::kRootWebArea) {
      if (web_root_position->IsNullPosition()) {
        return root_position;  // Original position is not in web contents.
      }

      // The previously saved web root is the shallowest in the forest of
      // accessibility trees.
      return web_root_position;
    }

    // Save this web root position and check if it is the shallowest in the
    // forest of accessibility trees.
    web_root_position = root_position->Clone();
    root_position = root_position->CreateParentPosition(move_direction);
  }
  return web_root_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtNextOffsetBoundary(
    ax::mojom::MoveDirection move_direction,
    BoundaryTextOffsetsFunc get_offsets) const {
  if (IsNullPosition() || get_offsets.is_null()) {
    return Clone();
  }

  AXPositionInstance text_position = AsTextPosition();
  base::span<const int32_t> boundary_offsets = get_offsets.Run(text_position);
  if (boundary_offsets.empty()) {
    return text_position;
  }

  switch (move_direction) {
    case ax::mojom::MoveDirection::kNone:
      NOTREACHED();
    case ax::mojom::MoveDirection::kBackward: {
      auto offsets_iterator =
          std::lower_bound(boundary_offsets.begin(), boundary_offsets.end(),
                           int32_t{text_position->text_offset_});
      // If there is no previous offset, the current offset should be
      // unchanged.
      if (offsets_iterator > boundary_offsets.begin()) {
        // Since we already checked if "boundary_offsets" are non-empty, we
        // can safely move the iterator one position back, even if it's
        // currently at the vector's end.
        --offsets_iterator;
        auto offsets_iterator_ref = *offsets_iterator;
        text_position->text_offset_ = static_cast<int>(offsets_iterator_ref);
        text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
      }
      break;
    }
    case ax::mojom::MoveDirection::kForward: {
      const auto offsets_iterator =
          std::upper_bound(boundary_offsets.begin(), boundary_offsets.end(),
                           int32_t{text_position->text_offset_});
      // If there is no next offset, the current offset should be unchanged.
      if (offsets_iterator < boundary_offsets.end()) {
        auto offsets_iterator_ref = *offsets_iterator;
        text_position->text_offset_ = static_cast<int>(offsets_iterator_ref);
        text_position->affinity_ = ax::mojom::TextAffinity::kDownstream;
      }
      break;
    }
  }

  return text_position;
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreatePositionAtFirstOffsetBoundary(
    ax::mojom::MoveDirection move_direction,
    BoundaryTextOffsetsFunc get_offsets) const {
  if (IsNullPosition() || get_offsets.is_null()) {
    return Clone();
  }

  AXPositionInstance text_position = AsTextPosition();
  base::span<const int32_t> boundary_offsets = get_offsets.Run(text_position);
  switch (move_direction) {
    case ax::mojom::MoveDirection::kNone:
      NOTREACHED();
    case ax::mojom::MoveDirection::kBackward:
      if (boundary_offsets.empty()) {
        return text_position->CreatePositionAtStartOfAnchor();
      } else {
        text_position->text_offset_ =
            int{boundary_offsets[boundary_offsets.size() - 1]};
        return text_position;
      }
      break;
    case ax::mojom::MoveDirection::kForward:
      if (boundary_offsets.empty()) {
        return text_position->CreatePositionAtEndOfAnchor();
      } else {
        text_position->text_offset_ = int{boundary_offsets[0]};
        return text_position;
      }
      break;
  }
}

template <class AXPositionType, class AXNodeType>
typename AXPosition<AXPositionType, AXNodeType>::AXPositionInstance
AXPosition<AXPositionType, AXNodeType>::CreateAdjacentLeafTextPosition(
    ax::mojom::MoveDirection move_direction) const {
  AXPositionInstance text_position = AsLeafTextPosition();

  switch (move_direction) {
    case ax::mojom::MoveDirection::kNone:
      NOTREACHED();
    case ax::mojom::MoveDirection::kBackward:
      // If we are at a text offset greater than 0, we will simply decrease
      // the offset by one; otherwise, we will create a position at the end of
      // the previous unignored leaf node with non-empty text and decrease its
      // offset.
      //
      // Note that a position located at offset 0 of an empty text node is
      // considered both at the start and at the end of its anchor, so the
      // following loop skips over empty text leaf nodes, which is expected
      // since those positions are equivalent to both the previous non-empty
      // leaf node's end and the next non-empty leaf node's start.
      while (text_position->AtStartOfAnchor() || text_position->IsIgnored()) {
        text_position = text_position
                            ->CreatePreviousLeafTextPosition(
                                base::BindRepeating(&AbortMoveAtRootBoundary))
                            ->CreatePositionAtEndOfAnchor();
      }
      if (!text_position->IsNullPosition()) {
        --text_position->text_offset_;
      }
      break;
    case ax::mojom::MoveDirection::kForward:
      // If we are at a text offset less than MaxTextOffset, we will simply
      // increase the offset by one; otherwise, we will create a position at
      // the start of the next unignored leaf node with non-empty text and
      // increase its offset.
      //
      // Same as the comment above: using AtEndOfAnchor is enough to skip
      // empty text nodes that are equivalent to the initial position.
      while (text_position->AtEndOfAnchor() || text_position->IsIgnored()) {
        text_position = text_position->CreateNextLeafTextPosition(
            base::BindRepeating(&AbortMoveAtRootBoundary));
      }
      if (!text_position->IsNullPosition()) {
        ++text_position->text_offset_;
      }
      break;
  }

  // TODO(crbug.com/590649109): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK(text_position->IsValid());
  return text_position;
}

template class EXPORT_TEMPLATE_DEFINE(AX_EXPORT)
    AXPosition<AXNodePosition, AXNode>;

}  // namespace ui
