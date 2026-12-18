// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_node_data.h"

#include <stddef.h>

#include <algorithm>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/gfx/geometry/transform.h"

namespace ui {

namespace {

bool IsFlagSet(uint32_t bitfield, uint32_t flag) {
  return (bitfield & (1U << flag)) != 0;
}

bool IsFlagSet(uint64_t bitfield, uint32_t flag) {
  return (bitfield & (1ULL << flag)) != 0;
}

uint32_t ModifyFlag(uint32_t bitfield, uint32_t flag, bool set) {
  return set ? (bitfield |= (1U << flag)) : (bitfield &= ~(1U << flag));
}

uint64_t ModifyFlag(uint64_t bitfield, uint32_t flag, bool set) {
  return set ? (bitfield |= (1ULL << flag)) : (bitfield &= ~(1ULL << flag));
}

std::string ActionsBitfieldToString(uint64_t actions) {
  std::vector<std::string> action_strs;
  action_strs.reserve(static_cast<size_t>(ax::mojom::Action::kMaxValue) + 1);
  for (uint32_t i = static_cast<uint32_t>(ax::mojom::Action::kNone) + 1;
       i <= static_cast<uint32_t>(ax::mojom::Action::kMaxValue); ++i) {
    if (IsFlagSet(actions, i)) {
      action_strs.push_back(ui::ToString(static_cast<ax::mojom::Action>(i)));
      actions = ModifyFlag(actions, i, false);
    }
  }
  return base::JoinString(action_strs, ",");
}

template <typename ItemType, typename ItemToStringFunction>
std::string VectorToString(const std::vector<ItemType>& items,
                           ItemToStringFunction itemToStringFunction) {
  std::vector<std::string> item_strs;
  item_strs.reserve(items.size());
  for (const auto& item : items) {
    std::string item_str = itemToStringFunction(item);
    if (item_str.empty()) {
      continue;
    }
    item_strs.push_back(std::move(item_str));
  }
  return base::JoinString(item_strs, ",");
}

std::string IntVectorToString(const std::vector<int32_t>& items) {
  return VectorToString(
      items, [](const int32_t item) { return base::NumberToString(item); });
}

// Helper function that finds a key in a vector of pairs by matching on the
// first value, and returns an iterator.
template <typename FirstType, typename SecondType>
typename std::vector<std::pair<FirstType, SecondType>>::const_iterator
FindInVectorOfPairs(
    FirstType first,
    const std::vector<std::pair<FirstType, SecondType>>& vector) {
  return std::ranges::find(vector, first,
                           &std::pair<FirstType, SecondType>::first);
}

}  // namespace

// Return true if |attr| is a node ID that would need to be mapped when
// renumbering the ids in a combined tree.
bool IsNodeIdIntAttribute(ax::mojom::IntAttribute attr) {
  switch (attr) {
    case ax::mojom::IntAttribute::kActivedescendantId:
    case ax::mojom::IntAttribute::kErrormessageIdDeprecated:
    case ax::mojom::IntAttribute::kInPageLinkTargetId:
    case ax::mojom::IntAttribute::kMemberOfId:
    case ax::mojom::IntAttribute::kNextOnLineId:
    case ax::mojom::IntAttribute::kPopupForId:
    case ax::mojom::IntAttribute::kPreviousOnLineId:
    case ax::mojom::IntAttribute::kTableHeaderIdDeprecated:
    case ax::mojom::IntAttribute::kTableColumnHeaderId:
    case ax::mojom::IntAttribute::kTableRowHeaderId:
    case ax::mojom::IntAttribute::kNextFocusId:
    case ax::mojom::IntAttribute::kPreviousFocusId:
    case ax::mojom::IntAttribute::kNextWindowFocusId:
    case ax::mojom::IntAttribute::kPreviousWindowFocusId:
      return true;

    // Note: all of the attributes are included here explicitly,
    // rather than using "default:", so that it's a compiler error to
    // add a new attribute without explicitly considering whether it's
    // a node id attribute or not.
    case ax::mojom::IntAttribute::kNone:
    case ax::mojom::IntAttribute::kDefaultActionVerb:
    case ax::mojom::IntAttribute::kScrollX:
    case ax::mojom::IntAttribute::kScrollXMin:
    case ax::mojom::IntAttribute::kScrollXMax:
    case ax::mojom::IntAttribute::kScrollY:
    case ax::mojom::IntAttribute::kScrollYMin:
    case ax::mojom::IntAttribute::kScrollYMax:
    case ax::mojom::IntAttribute::kTextSelStart:
    case ax::mojom::IntAttribute::kTextSelEnd:
    case ax::mojom::IntAttribute::kTableRowCount:
    case ax::mojom::IntAttribute::kTableColumnCount:
    case ax::mojom::IntAttribute::kTableRowIndex:
    case ax::mojom::IntAttribute::kTableColumnIndex:
    case ax::mojom::IntAttribute::kTableCellColumnIndex:
    case ax::mojom::IntAttribute::kTableCellColumnSpan:
    case ax::mojom::IntAttribute::kTableCellRowIndex:
    case ax::mojom::IntAttribute::kTableCellRowSpan:
    case ax::mojom::IntAttribute::kSortDirection:
    case ax::mojom::IntAttribute::kHierarchicalLevel:
    case ax::mojom::IntAttribute::kNameFrom:
    case ax::mojom::IntAttribute::kDescriptionFrom:
    case ax::mojom::IntAttribute::kDetailsFrom:
    case ax::mojom::IntAttribute::kSetSize:
    case ax::mojom::IntAttribute::kPosInSet:
    case ax::mojom::IntAttribute::kColorValue:
    case ax::mojom::IntAttribute::kAriaCurrentState:
    case ax::mojom::IntAttribute::kHasPopup:
    case ax::mojom::IntAttribute::kIsPopup:
    case ax::mojom::IntAttribute::kBackgroundColor:
    case ax::mojom::IntAttribute::kColor:
    case ax::mojom::IntAttribute::kInvalidState:
    case ax::mojom::IntAttribute::kCheckedState:
    case ax::mojom::IntAttribute::kRestriction:
    case ax::mojom::IntAttribute::kListStyle:
    case ax::mojom::IntAttribute::kTextAlign:
    case ax::mojom::IntAttribute::kTextDirection:
    case ax::mojom::IntAttribute::kTextPosition:
    case ax::mojom::IntAttribute::kTextStyle:
    case ax::mojom::IntAttribute::kTextOverlineStyle:
    case ax::mojom::IntAttribute::kTextStrikethroughStyle:
    case ax::mojom::IntAttribute::kTextUnderlineStyle:
    case ax::mojom::IntAttribute::kAriaColumnCount:
    case ax::mojom::IntAttribute::kAriaCellColumnIndex:
    case ax::mojom::IntAttribute::kAriaCellColumnSpan:
    case ax::mojom::IntAttribute::kAriaRowCount:
    case ax::mojom::IntAttribute::kAriaCellRowIndex:
    case ax::mojom::IntAttribute::kAriaCellRowSpan:
    case ax::mojom::IntAttribute::kImageAnnotationStatus:
    case ax::mojom::IntAttribute::kMaxLength:
    case ax::mojom::IntAttribute::kDropeffectDeprecated:
    case ax::mojom::IntAttribute::kDOMNodeIdDeprecated:
    case ax::mojom::IntAttribute::kAriaNotificationInterruptDeprecated:
    case ax::mojom::IntAttribute::kAriaNotificationPriorityDeprecated:
    case ax::mojom::IntAttribute::kPaintOrder:
    case ax::mojom::IntAttribute::kCommittedTextLength:
      return false;
  }

  NOTREACHED();
}

// Returns true if |attr| contains a vector of node ids that would need
// to be mapped when renumbering the ids in a combined tree.
bool IsNodeIdIntListAttribute(ax::mojom::IntListAttribute attr) {
  switch (attr) {
    case ax::mojom::IntListAttribute::kIndirectChildIds:
    case ax::mojom::IntListAttribute::kActionsIds:
    case ax::mojom::IntListAttribute::kControlsIds:
    case ax::mojom::IntListAttribute::kDetailsIds:
    case ax::mojom::IntListAttribute::kDescribedbyIds:
    case ax::mojom::IntListAttribute::kErrormessageIds:
    case ax::mojom::IntListAttribute::kFlowtoIds:
    case ax::mojom::IntListAttribute::kLabelledbyIds:
    case ax::mojom::IntListAttribute::kRadioGroupIds:
      return true;

    // Note: all of the attributes are included here explicitly,
    // rather than using "default:", so that it's a compiler error to
    // add a new attribute without explicitly considering whether it's
    // a node id attribute or not.
    case ax::mojom::IntListAttribute::kNone:
    case ax::mojom::IntListAttribute::kMarkerTypes:
    case ax::mojom::IntListAttribute::kMarkerStarts:
    case ax::mojom::IntListAttribute::kMarkerEnds:
    case ax::mojom::IntListAttribute::kHighlightTypes:
    case ax::mojom::IntListAttribute::kCaretBounds:
    case ax::mojom::IntListAttribute::kCharacterOffsets:
    case ax::mojom::IntListAttribute::kLineStarts:
    case ax::mojom::IntListAttribute::kLineEnds:
    case ax::mojom::IntListAttribute::kSentenceStarts:
    case ax::mojom::IntListAttribute::kSentenceEnds:
    case ax::mojom::IntListAttribute::kWordStarts:
    case ax::mojom::IntListAttribute::kWordEnds:
    case ax::mojom::IntListAttribute::kCustomActionIds:
    case ax::mojom::IntListAttribute::kTextOperationStartOffsets:
    case ax::mojom::IntListAttribute::kTextOperationEndOffsets:
    case ax::mojom::IntListAttribute::kTextOperationEndAnchorIds:
    case ax::mojom::IntListAttribute::kTextOperationStartAnchorIds:
    case ax::mojom::IntListAttribute::kTextOperations:
    case ax::mojom::IntListAttribute::kAriaNotificationInterruptProperties:
    case ax::mojom::IntListAttribute::kAriaNotificationPriorityProperties:
      return false;
  }
}

AXNodeData::AXNodeData() : role(ax::mojom::Role::kUnknown) {}

AXNodeData::~AXNodeData() = default;

AXNodeData::AXNodeData(const AXNodeData& other) {
  id = other.id;
  role = other.role;
  state = other.state;
  actions = other.actions;
  string_attributes = other.string_attributes;
  int_attributes = other.int_attributes;
  float_attributes = other.float_attributes;
  bool_attributes = other.bool_attributes;
  intlist_attributes = other.intlist_attributes;
  stringlist_attributes = other.stringlist_attributes;
  html_attributes = other.html_attributes;
  child_ids = other.child_ids;
  relative_bounds = other.relative_bounds;
}

AXNodeData::AXNodeData(AXNodeData&& other) noexcept {
  id = other.id;
  role = other.role;
  state = other.state;
  actions = other.actions;
  string_attributes = std::move(other.string_attributes);
  int_attributes = std::move(other.int_attributes);
  float_attributes = std::move(other.float_attributes);
  bool_attributes = std::move(other.bool_attributes);
  intlist_attributes = std::move(other.intlist_attributes);
  stringlist_attributes = std::move(other.stringlist_attributes);
  html_attributes.swap(other.html_attributes);
  child_ids.swap(other.child_ids);
  relative_bounds = std::move(other.relative_bounds);

  other.id = kInvalidAXNodeID;
  other.role = ax::mojom::Role::kUnknown;
  other.state = AXStates(0U);
  other.actions = 0ULL;
  other.bool_attributes = {};
}

AXNodeData& AXNodeData::operator=(const AXNodeData& other) {
  id = other.id;
  role = other.role;
  state = other.state;
  actions = other.actions;
  string_attributes = other.string_attributes;
  int_attributes = other.int_attributes;
  float_attributes = other.float_attributes;
  bool_attributes = other.bool_attributes;
  intlist_attributes = other.intlist_attributes;
  stringlist_attributes = other.stringlist_attributes;
  html_attributes = other.html_attributes;
  child_ids = other.child_ids;
  relative_bounds = other.relative_bounds;
  return *this;
}

AXNodeData& AXNodeData::operator=(AXNodeData&& other) noexcept {
  if (this == &other) {
    return *this;
  }
  id = other.id;
  role = other.role;
  state = other.state;
  actions = other.actions;
  string_attributes = std::move(other.string_attributes);
  int_attributes = std::move(other.int_attributes);
  float_attributes = std::move(other.float_attributes);
  bool_attributes = std::move(other.bool_attributes);
  intlist_attributes = std::move(other.intlist_attributes);
  stringlist_attributes = std::move(other.stringlist_attributes);
  html_attributes = std::move(other.html_attributes);
  child_ids = std::move(other.child_ids);
  relative_bounds = std::move(other.relative_bounds);

  other.id = kInvalidAXNodeID;
  other.role = ax::mojom::Role::kUnknown;
  other.state = AXStates(0U);
  other.actions = 0ULL;
  other.bool_attributes = {};
  return *this;
}

void AXNodeData::AddChildTreeId(const AXTreeID& tree_id) {
  if (HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId)) {
    RemoveStringAttribute(ax::mojom::StringAttribute::kChildTreeId);
  }
  if (tree_id.type() == ax::mojom::AXTreeIDType::kUnknown) {
    DUMP_WILL_BE_NOTREACHED();
    return;
  }
  std::string tree_id_str = tree_id.ToString();
  CHECK(!tree_id_str.empty(), base::NotFatalUntil::M163);
  string_attributes.Set(ax::mojom::StringAttribute::kChildTreeId,
                        std::move(tree_id_str));
}

bool AXNodeData::HasChildTreeID() const {
  return HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId);
}

std::optional<AXTreeID> AXNodeData::GetChildTreeID() const {
  if (!HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId)) {
    return std::nullopt;
  }

  const std::string& child_tree_id_str =
      GetStringAttribute(ax::mojom::StringAttribute::kChildTreeId);
  CHECK(!child_tree_id_str.empty(), base::NotFatalUntil::M163);
  return AXTreeID::FromString(child_tree_id_str);
}

AXTextAttributes AXNodeData::GetTextAttributes() const {
  return AXTextAttributes(*this);
}

int AXNodeData::GetDOMNodeId() const {
  return id > 0 ? id : 0;
}

void AXNodeData::SetName(const std::string& name) {
  // Elements with role='presentation' have Role::kNone. They should not be
  // named. Objects with Role::kUnknown were never given a role. This check
  // is only relevant if the name is not empty.
  // TODO(crbug.com/40863978): It would be nice to have a means to set the name
  // and role at the same time to avoid this ordering requirement.
  DCHECK(name.empty() ||
         (role != ax::mojom::Role::kNone && role != ax::mojom::Role::kUnknown))
      << "Cannot set name to '" << name << "' on class: '"
      << GetStringAttribute(ax::mojom::StringAttribute::kClassName)
      << "' because a valid role is needed to set the default NameFrom "
         "attribute. Set the role first.";

  string_attributes.Set(ax::mojom::StringAttribute::kName, name);

  // It is possible for `SetName`/`SetNameChecked` to be called after
  // `SetNameExplicitlyEmpty`.
  if (!name.empty() &&
      GetNameFrom() == ax::mojom::NameFrom::kAttributeExplicitlyEmpty) {
    RemoveIntAttribute(ax::mojom::IntAttribute::kNameFrom);
  }

  if (HasIntAttribute(ax::mojom::IntAttribute::kNameFrom))
    return;
  // Since this method is mostly used by tests which don't always set the
  // "NameFrom" attribute, we need to set it here to the most likely value if
  // not set, otherwise code that tries to calculate the node's inner text, its
  // hypertext, or even its value, might not know whether to include the name in
  // the result or not.
  //
  // For example, if there is a text field, but it is empty, i.e. it has no
  // value, its value could be its name if "NameFrom" is set to "kPlaceholder"
  // or to "kContents" but not if it's set to "kAttribute". Similarly, if there
  // is a button without any unignored children, it's name can only be
  // equivalent to its inner text if "NameFrom" is set to "kContents" or to
  // "kValue", but not if it is set to "kAttribute".
  if (IsText(role)) {
    SetNameFrom(ax::mojom::NameFrom::kContents);
  } else {
    SetNameFrom(ax::mojom::NameFrom::kAttribute);
  }
}

void AXNodeData::SetName(const std::u16string& name) {
  SetName(base::UTF16ToUTF8(name));
}

void AXNodeData::SetNameChecked(const std::string& name) {
  SetName(name);

  // We do this check after calling `SetName` because `SetName` handles the
  // case where it is called after `SetNameExplicitlyEmpty` by removing the
  // existing `NameFrom::kAttributeExplicitlyEmpty`.
  DCHECK_EQ(name.empty(),
            GetNameFrom() == ax::mojom::NameFrom::kAttributeExplicitlyEmpty)
      << "If the accessible name of Role::" << role << " class: '"
      << GetStringAttribute(ax::mojom::StringAttribute::kClassName)
      << "' is being set to an empty string to improve the "
         "user experience, call `SetNameExplicitlyEmpty` instead of `SetName`.";
}

void AXNodeData::SetNameChecked(const std::u16string& name) {
  SetNameChecked(base::UTF16ToUTF8(name));
}

void AXNodeData::SetNameExplicitlyEmpty() {
  SetNameFrom(ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  SetName(std::string());
}

void AXNodeData::SetDescription(const std::string& description) {
  AddStringAttribute(ax::mojom::StringAttribute::kDescription, description);

  // It is possible for `SetDescription` to be called after
  // `SetDescriptionExplicitlyEmpty`.
  if (!description.empty() &&
      GetDescriptionFrom() ==
          ax::mojom::DescriptionFrom::kAttributeExplicitlyEmpty) {
    RemoveIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom);
  }

  DCHECK_EQ(description.empty(),
            GetDescriptionFrom() ==
                ax::mojom::DescriptionFrom::kAttributeExplicitlyEmpty)
      << "If the accessible description of Role::" << role << " class: '"
      << GetStringAttribute(ax::mojom::StringAttribute::kClassName)
      << "' is being set to an empty string to improve the user experience, "
         "call SetDescriptionExplicitlyEmpty instead of SetDescription.";

  if (HasIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom))
    return;

  SetDescriptionFrom(ax::mojom::DescriptionFrom::kAriaDescription);
}

void AXNodeData::SetDescription(const std::u16string& description) {
  SetDescription(base::UTF16ToUTF8(description));
}

void AXNodeData::SetDescriptionExplicitlyEmpty() {
  SetDescriptionFrom(ax::mojom::DescriptionFrom::kAttributeExplicitlyEmpty);
  SetDescription(std::string());
}

void AXNodeData::SetValue(const std::string& value) {
  AddStringAttribute(ax::mojom::StringAttribute::kValue, value);
}

void AXNodeData::SetValue(const std::u16string& value) {
  SetValue(base::UTF16ToUTF8(value));
}

bool AXNodeData::HasAction(ax::mojom::Action action) const {
  return IsFlagSet(actions, static_cast<uint32_t>(action));
}

bool AXNodeData::HasTextStyle(ax::mojom::TextStyle text_style_enum) const {
  int32_t style = GetIntAttribute(ax::mojom::IntAttribute::kTextStyle);
  return IsFlagSet(static_cast<uint32_t>(style),
                   static_cast<uint32_t>(text_style_enum));
}

void AXNodeData::AddAction(ax::mojom::Action action_enum) {
  switch (action_enum) {
    case ax::mojom::Action::kNone:
      NOTREACHED();

    // Note: all of the attributes are included here explicitly, rather than
    // using "default:", so that it's a compiler error to add a new action
    // without explicitly considering whether there are mutually exclusive
    // actions that can be performed on a UI control at the same time.
    case ax::mojom::Action::kBlur:
    case ax::mojom::Action::kFocus: {
      ax::mojom::Action excluded_action =
          (action_enum == ax::mojom::Action::kBlur) ? ax::mojom::Action::kFocus
                                                    : ax::mojom::Action::kBlur;
      DCHECK(!HasAction(excluded_action)) << excluded_action;
      break;
    }

    case ax::mojom::Action::kClearAccessibilityFocus:
    case ax::mojom::Action::kCollapse:
    case ax::mojom::Action::kCustomAction:
    case ax::mojom::Action::kDecrement:
    case ax::mojom::Action::kDoDefault:
    case ax::mojom::Action::kExpand:
    case ax::mojom::Action::kGetImageData:
    case ax::mojom::Action::kHitTest:
    case ax::mojom::Action::kIncrement:
    case ax::mojom::Action::kInternalInvalidateTree:
    case ax::mojom::Action::kLoadInlineTextBoxes:
    case ax::mojom::Action::kReplaceRanges:
    case ax::mojom::Action::kReplaceSelectedText:
    case ax::mojom::Action::kScrollToMakeVisible:
    case ax::mojom::Action::kScrollToPoint:
    case ax::mojom::Action::kScrollToPositionAtRowColumn:
    case ax::mojom::Action::kSetAccessibilityFocus:
    case ax::mojom::Action::kSetScrollOffset:
    case ax::mojom::Action::kSetSelection:
    case ax::mojom::Action::kSetSequentialFocusNavigationStartingPoint:
    case ax::mojom::Action::kSetValue:
    case ax::mojom::Action::kShowContextMenu:
    case ax::mojom::Action::kScrollBackward:
    case ax::mojom::Action::kScrollForward:
    case ax::mojom::Action::kScrollUp:
    case ax::mojom::Action::kScrollDown:
    case ax::mojom::Action::kScrollLeft:
    case ax::mojom::Action::kScrollRight:
    case ax::mojom::Action::kGetTextLocation:
    case ax::mojom::Action::kAnnotatePageImages:
    case ax::mojom::Action::kSignalEndOfTest:
    case ax::mojom::Action::kHideTooltip:
    case ax::mojom::Action::kShowTooltip:
    case ax::mojom::Action::kStitchChildTree:
    case ax::mojom::Action::kResumeMedia:
    case ax::mojom::Action::kStartDuckingMedia:
    case ax::mojom::Action::kStopDuckingMedia:
    case ax::mojom::Action::kSuspendMedia:
    case ax::mojom::Action::kLongClick:
    case ax::mojom::Action::kRequestLayoutBasedAction:
    case ax::mojom::Action::kCopy:
    case ax::mojom::Action::kCut:
    case ax::mojom::Action::kImeEnter:
    case ax::mojom::Action::kPaste:
      break;
  }

  actions = ModifyFlag(actions, static_cast<uint32_t>(action_enum), true);
}

void AXNodeData::RemoveAction(ax::mojom::Action action_enum) {
  CHECK_GT(static_cast<int>(action_enum),
           static_cast<int>(ax::mojom::Action::kNone),
           base::NotFatalUntil::M163);
  CHECK_LE(static_cast<int>(action_enum),
           static_cast<int>(ax::mojom::Action::kMaxValue),
           base::NotFatalUntil::M163);
  actions = ModifyFlag(actions, static_cast<uint64_t>(action_enum), false);
}

void AXNodeData::AddTextStyle(ax::mojom::TextStyle text_style_enum) {
  CHECK_GE(static_cast<int>(text_style_enum),
           static_cast<int>(ax::mojom::TextStyle::kMinValue),
           base::NotFatalUntil::M163);
  CHECK_LE(static_cast<int>(text_style_enum),
           static_cast<int>(ax::mojom::TextStyle::kMaxValue),
           base::NotFatalUntil::M163);
  int32_t style = GetIntAttribute(ax::mojom::IntAttribute::kTextStyle);
  style = ModifyFlag(static_cast<uint32_t>(style),
                     static_cast<uint32_t>(text_style_enum), true);
  RemoveIntAttribute(ax::mojom::IntAttribute::kTextStyle);
  AddIntAttribute(ax::mojom::IntAttribute::kTextStyle, style);
}

ax::mojom::CheckedState AXNodeData::GetCheckedState() const {
  return static_cast<ax::mojom::CheckedState>(
      GetIntAttribute(ax::mojom::IntAttribute::kCheckedState));
}

void AXNodeData::SetCheckedState(ax::mojom::CheckedState checked_state) {
  if (HasCheckedState())
    RemoveIntAttribute(ax::mojom::IntAttribute::kCheckedState);
  if (checked_state != ax::mojom::CheckedState::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kCheckedState,
                    static_cast<int32_t>(checked_state));
  }
}

bool AXNodeData::HasCheckedState() const {
  return HasIntAttribute(ax::mojom::IntAttribute::kCheckedState);
}

ax::mojom::DefaultActionVerb AXNodeData::GetDefaultActionVerb() const {
  return static_cast<ax::mojom::DefaultActionVerb>(
      GetIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb));
}

void AXNodeData::SetDefaultActionVerb(
    ax::mojom::DefaultActionVerb default_action_verb) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb))
    RemoveIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb);
  if (default_action_verb != ax::mojom::DefaultActionVerb::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb,
                    static_cast<int32_t>(default_action_verb));
  }
}

int AXNodeData::GetPaintOrder() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kPaintOrder);
}

ax::mojom::HasPopup AXNodeData::GetHasPopup() const {
  return static_cast<ax::mojom::HasPopup>(
      GetIntAttribute(ax::mojom::IntAttribute::kHasPopup));
}

void AXNodeData::SetHasPopup(ax::mojom::HasPopup has_popup) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kHasPopup))
    RemoveIntAttribute(ax::mojom::IntAttribute::kHasPopup);
  if (has_popup != ax::mojom::HasPopup::kFalse) {
    AddIntAttribute(ax::mojom::IntAttribute::kHasPopup,
                    static_cast<int32_t>(has_popup));
  }
}

ax::mojom::IsPopup AXNodeData::GetIsPopup() const {
  return static_cast<ax::mojom::IsPopup>(
      GetIntAttribute(ax::mojom::IntAttribute::kIsPopup));
}

void AXNodeData::SetIsPopup(ax::mojom::IsPopup is_popup) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kIsPopup)) {
    RemoveIntAttribute(ax::mojom::IntAttribute::kIsPopup);
  }
  if (is_popup != ax::mojom::IsPopup::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kIsPopup,
                    static_cast<int32_t>(is_popup));
  }
}

ax::mojom::InvalidState AXNodeData::GetInvalidState() const {
  return static_cast<ax::mojom::InvalidState>(
      GetIntAttribute(ax::mojom::IntAttribute::kInvalidState));
}

void AXNodeData::SetInvalidState(ax::mojom::InvalidState invalid_state) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kInvalidState))
    RemoveIntAttribute(ax::mojom::IntAttribute::kInvalidState);
  if (invalid_state != ax::mojom::InvalidState::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kInvalidState,
                    static_cast<int32_t>(invalid_state));
  }
}

ax::mojom::NameFrom AXNodeData::GetNameFrom() const {
  return static_cast<ax::mojom::NameFrom>(
      GetIntAttribute(ax::mojom::IntAttribute::kNameFrom));
}

void AXNodeData::SetNameFrom(ax::mojom::NameFrom name_from) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kNameFrom))
    RemoveIntAttribute(ax::mojom::IntAttribute::kNameFrom);
  if (name_from != ax::mojom::NameFrom::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kNameFrom,
                    static_cast<int32_t>(name_from));
  }
}

ax::mojom::DescriptionFrom AXNodeData::GetDescriptionFrom() const {
  return static_cast<ax::mojom::DescriptionFrom>(
      GetIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom));
}

void AXNodeData::SetDescriptionFrom(
    ax::mojom::DescriptionFrom description_from) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom))
    RemoveIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom);
  if (description_from != ax::mojom::DescriptionFrom::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kDescriptionFrom,
                    static_cast<int32_t>(description_from));
  }
}

ax::mojom::DetailsFrom AXNodeData::GetDetailsFrom() const {
  return static_cast<ax::mojom::DetailsFrom>(
      GetIntAttribute(ax::mojom::IntAttribute::kDetailsFrom));
}

void AXNodeData::SetDetailsFrom(ax::mojom::DetailsFrom details_from) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kDetailsFrom)) {
    RemoveIntAttribute(ax::mojom::IntAttribute::kDetailsFrom);
  }
  AddIntAttribute(ax::mojom::IntAttribute::kDetailsFrom,
                  static_cast<int32_t>(details_from));
}

ax::mojom::TextPosition AXNodeData::GetTextPosition() const {
  return static_cast<ax::mojom::TextPosition>(
      GetIntAttribute(ax::mojom::IntAttribute::kTextPosition));
}

void AXNodeData::SetTextPosition(ax::mojom::TextPosition text_position) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kTextPosition))
    RemoveIntAttribute(ax::mojom::IntAttribute::kTextPosition);
  if (text_position != ax::mojom::TextPosition::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kTextPosition,
                    static_cast<int32_t>(text_position));
  }
}

ax::mojom::ImageAnnotationStatus AXNodeData::GetImageAnnotationStatus() const {
  return static_cast<ax::mojom::ImageAnnotationStatus>(
      GetIntAttribute(ax::mojom::IntAttribute::kImageAnnotationStatus));
}

void AXNodeData::SetImageAnnotationStatus(
    ax::mojom::ImageAnnotationStatus status) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kImageAnnotationStatus))
    RemoveIntAttribute(ax::mojom::IntAttribute::kImageAnnotationStatus);
  if (status != ax::mojom::ImageAnnotationStatus::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kImageAnnotationStatus,
                    static_cast<int32_t>(status));
  }
}

ax::mojom::Restriction AXNodeData::GetRestriction() const {
  return static_cast<ax::mojom::Restriction>(
      GetIntAttribute(ax::mojom::IntAttribute::kRestriction));
}

void AXNodeData::SetRestriction(ax::mojom::Restriction restriction) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kRestriction))
    RemoveIntAttribute(ax::mojom::IntAttribute::kRestriction);
  if (restriction != ax::mojom::Restriction::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kRestriction,
                    static_cast<int32_t>(restriction));
  }
}

ax::mojom::ListStyle AXNodeData::GetListStyle() const {
  return static_cast<ax::mojom::ListStyle>(
      GetIntAttribute(ax::mojom::IntAttribute::kListStyle));
}

void AXNodeData::SetListStyle(ax::mojom::ListStyle list_style) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kListStyle))
    RemoveIntAttribute(ax::mojom::IntAttribute::kListStyle);
  if (list_style != ax::mojom::ListStyle::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kListStyle,
                    static_cast<int32_t>(list_style));
  }
}

ax::mojom::TextAlign AXNodeData::GetTextAlign() const {
  return static_cast<ax::mojom::TextAlign>(
      GetIntAttribute(ax::mojom::IntAttribute::kTextAlign));
}

void AXNodeData::SetTextAlign(ax::mojom::TextAlign text_align) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kTextAlign))
    RemoveIntAttribute(ax::mojom::IntAttribute::kTextAlign);
  AddIntAttribute(ax::mojom::IntAttribute::kTextAlign,
                  static_cast<int32_t>(text_align));
}

ax::mojom::WritingDirection AXNodeData::GetTextDirection() const {
  return static_cast<ax::mojom::WritingDirection>(
      GetIntAttribute(ax::mojom::IntAttribute::kTextDirection));
}

void AXNodeData::SetTextDirection(ax::mojom::WritingDirection text_direction) {
  if (HasIntAttribute(ax::mojom::IntAttribute::kTextDirection))
    RemoveIntAttribute(ax::mojom::IntAttribute::kTextDirection);
  if (text_direction != ax::mojom::WritingDirection::kNone) {
    AddIntAttribute(ax::mojom::IntAttribute::kTextDirection,
                    static_cast<int32_t>(text_direction));
  }
}

bool AXNodeData::IsActivatable() const {
  return IsTextField() || role == ax::mojom::Role::kListBox;
}

bool AXNodeData::IsActiveLiveRegionRoot() const {
  if (!HasStringAttribute(ax::mojom::StringAttribute::kLiveStatus)) {
    return false;
  }
  const std::string& aria_live_status =
      GetStringAttribute(ax::mojom::StringAttribute::kLiveStatus);
  return aria_live_status != "off";
}

bool AXNodeData::IsAtomicLiveRegionRoot() const {
  return GetBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic);
}

bool AXNodeData::IsButtonPressed() const {
  // Currently there is no internal representation for |aria-pressed|, and
  // we map |aria-pressed="true"| to ax::mojom::CheckedState::kTrue for a native
  // button or role="button".
  // https://www.w3.org/TR/wai-aria-1.1/#aria-pressed
  if (IsButton(role) && GetCheckedState() == ax::mojom::CheckedState::kTrue)
    return true;
  return false;
}

bool AXNodeData::IsClickable() const {
  // If it has a custom default action verb except for
  // ax::mojom::DefaultActionVerb::kClickAncestor, it's definitely clickable.
  // ax::mojom::DefaultActionVerb::kClickAncestor is used when an element with a
  // click listener is present in its ancestry chain.
  if (HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb) &&
      (GetDefaultActionVerb() != ax::mojom::DefaultActionVerb::kClickAncestor))
    return true;

  return ui::IsClickable(role);
}

bool AXNodeData::IsStructuralElementContainedInActiveLiveRegion() const {
  if (!HasStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus)) {
    return false;
  }
  const std::string& aria_container_live_status =
      GetStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus);

  return aria_container_live_status != "off";
}

bool AXNodeData::IsContainedInActiveLiveRegion() const {
  if (!HasStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus)) {
    return false;
  }

  const std::string& aria_container_live_status =
      GetStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus);

  return aria_container_live_status != "off" &&
         HasStringAttribute(ax::mojom::StringAttribute::kName);
}

bool AXNodeData::IsContainedInAtomicLiveRegion() const {
  return GetBoolAttribute(ax::mojom::BoolAttribute::kContainerLiveAtomic);
}

bool AXNodeData::IsSelectable() const {
  // It's selectable if it has the attribute, whether it's true or false.
  return HasBoolAttribute(ax::mojom::BoolAttribute::kSelected) &&
         GetRestriction() != ax::mojom::Restriction::kDisabled;
}

bool AXNodeData::IsIgnored() const {
  return HasState(ax::mojom::State::kIgnored) || role == ax::mojom::Role::kNone;
}

bool AXNodeData::IsInvisible() const {
  return HasState(ax::mojom::State::kInvisible);
}

bool AXNodeData::IsInvisibleOrIgnored() const {
  return IsIgnored() || IsInvisible();
}

bool AXNodeData::IsInvocable() const {
  // A control is "invocable" if it initiates an action when activated but
  // does not maintain any state. A control that maintains state when activated
  // would be considered a toggle or expand-collapse element - these elements
  // are "clickable" but not "invocable". Similarly, if the action only involves
  // activating the control, such as when clicking a text field, the control is
  // not considered "invocable". However, all links are always invocable.
  return IsLink(role) || (IsClickable() && !IsActivatable() &&
                          !SupportsExpandCollapse() && !SupportsToggle(role));
}

bool AXNodeData::IsMenuButton() const {
  // According to the WAI-ARIA spec, a menu button is a native button or an ARIA
  // role="button" that opens a menu. Although ARIA does not include a role
  // specifically for menu buttons, screen readers identify buttons that have
  // aria-haspopup="true" or aria-haspopup="menu" as menu buttons, and Blink
  // maps both to HasPopup::kMenu.
  // https://www.w3.org/TR/wai-aria-practices/#menubutton
  // https://www.w3.org/TR/wai-aria-1.1/#aria-haspopup
  if (IsButton(role) && GetHasPopup() == ax::mojom::HasPopup::kMenu)
    return true;

  return false;
}

bool AXNodeData::IsTextField() const {
  if (HasState(ax::mojom::State::kIgnored)) {
    return false;
  }
  return IsAtomicTextField() || IsNonAtomicTextField();
}

bool AXNodeData::IsPasswordField() const {
  return IsTextField() && HasState(ax::mojom::State::kProtected);
}

bool AXNodeData::IsAtomicTextField() const {
  // The ARIA spec suggests a textbox or a searchbox is a simple text field,
  // like an <input> or <textarea> depending on aria-multiline. However there is
  // nothing to stop an author from adding the textbox role to a
  // non-contenteditable element, or from adding or removing non-plain-text
  // nodes. If we treat the textbox role as atomic when contenteditable is not
  // set, it can break accessibility by pruning interactive elements from the
  // accessibility tree. Therefore, until we have a reliable means to identify
  // truly atomic ARIA textboxes, we treat them as non-atomic in Blink.
  return (ui::IsTextField(role) || IsSpinnerTextField()) &&
         !GetBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot);
}

bool AXNodeData::IsNonAtomicTextField() const {
  return GetBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot);
}

bool AXNodeData::IsSpinnerTextField() const {
  // All root editable nodes that have the role `spinbutton` should be treated
  // as spinner text fields, this is so that the node does not lose
  // TextField characteristics that are exposed so that ATs can interact with
  // the node appropriately. Like for example, using left and right arrow keys
  // to scan and read out the characters in the text field.
  if (role != ax::mojom::Role::kSpinButton)
    return false;
  if (!HasState(ax::mojom::State::kEditable))
    return false;
  // Nodes that inherited their editable state should not be included.
  return !(
      HasState(ax::mojom::State::kRichlyEditable) &&
      !GetBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot));
}

bool AXNodeData::IsRangeValueSupported() const {
  if (role == ax::mojom::Role::kSplitter) {
    // According to the ARIA spec, role="separator" acts as a splitter only
    // when focusable, and supports a range only in that case.
    return HasState(ax::mojom::State::kFocusable);
  }
  return ui::IsRangeValueSupported(role);
}

bool AXNodeData::SupportsExpandCollapse() const {
  if (GetHasPopup() != ax::mojom::HasPopup::kFalse ||
      HasState(ax::mojom::State::kExpanded) ||
      HasState(ax::mojom::State::kCollapsed))
    return true;

  return ui::SupportsExpandCollapse(role);
}

bool AXNodeData::HasValidAXNodeIDsFromRenderer() const {
  if (!IsValidAXNodeIDFromRenderer(id)) {
    return false;
  }
  for (AXNodeID child_id : child_ids) {
    if (!IsValidAXNodeIDFromRenderer(child_id)) {
      return false;
    }
  }
  return true;
}

// TODO(accessibility) Consider reusing code from AXTreeFormatterBlink, where
// the |verbose| parameter alters the property filter. Would remove ~800 lines.
std::string AXNodeData::ToString(bool verbose) const {
  std::string result;

  // Most important properties are provided first.
  base::StrAppend(&result, {"id=", base::NumberToString(id), " ",
                            ui::ToString(role), ui::ToString(state)});

  if (HasStringAttribute(ax::mojom::StringAttribute::kHtmlTag)) {
    result += base::StringPrintf(
        " <%s",
        GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag).c_str());
    if (HasStringAttribute(ax::mojom::StringAttribute::kClassName)) {
      result += base::StringPrintf(
          ".%s",
          GetStringAttribute(ax::mojom::StringAttribute::kClassName).c_str());
    }
    if (HasStringAttribute(ax::mojom::StringAttribute::kHtmlId)) {
      const std::string& id_attr =
          GetStringAttribute(ax::mojom::StringAttribute::kHtmlId);
      result += base::StringPrintf("#%s", id_attr.c_str());
    }
    result += ">";
  } else if (HasStringAttribute(ax::mojom::StringAttribute::kClassName)) {
    base::StrAppend(
        &result, {" class_name=",
                  GetStringAttribute(ax::mojom::StringAttribute::kClassName)});
  }

  if (HasStringAttribute(ax::mojom::StringAttribute::kRole)) {
    base::StrAppend(
        &result,
        {" aria_role=", GetStringAttribute(ax::mojom::StringAttribute::kRole)});
  }

  if (HasStringAttribute(ax::mojom::StringAttribute::kName)) {
    base::StrAppend(
        &result,
        {" name=", GetStringAttribute(ax::mojom::StringAttribute::kName)});
  }

  // TODO(accessibility) Blink a11y shouldn't serialize name_from field for
  // text, because it's always contents, and is just adding noise.
  if (!ui::IsText(role) &&
      HasIntAttribute(ax::mojom::IntAttribute::kNameFrom)) {
    base::StrAppend(
        &result, {" name_from=",
                  ui::ToString(static_cast<ax::mojom::NameFrom>(
                      GetIntAttribute(ax::mojom::IntAttribute::kNameFrom)))});
  }

  if (HasStringAttribute(ax::mojom::StringAttribute::kUrl)) {
    base::StrAppend(
        &result,
        {" url=", GetStringAttribute(ax::mojom::StringAttribute::kUrl)});
  }

  if (HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId)) {
    result += " has_child_tree";
  }

  if (GetBoolAttribute(ax::mojom::BoolAttribute::kClipsChildren)) {
    result += " clips_children";
  }

  if (GetBoolAttribute(ax::mojom::BoolAttribute::kBusy)) {
    result += " busy";
  }

  if (HasStringAttribute(ax::mojom::StringAttribute::kDisplay)) {
    const std::string& str =
        GetStringAttribute(ax::mojom::StringAttribute::kDisplay);
    // Show CSS display type if it is interesting.
    if (str != "block") {
      base::StrAppend(&result, {" display=", str});
    }
  }

  if (!child_ids.empty()) {
    base::StrAppend(&result, {" child_ids=", IntVectorToString(child_ids)});
  }

  if (!verbose) {
    return result;
  }

  // Properties of lesser importance are provided if verbose is set to true.

  base::StrAppend(&result, {" ", relative_bounds.ToString()});

  for (const auto [attribute, int_value] : int_attributes) {
    std::string value = base::NumberToString(int_value);
    switch (attribute) {
      case ax::mojom::IntAttribute::kDefaultActionVerb:
        base::StrAppend(
            &result,
            {" action=", ui::ToString(static_cast<ax::mojom::DefaultActionVerb>(
                             int_value))});
        break;
      case ax::mojom::IntAttribute::kScrollX:
        base::StrAppend(&result, {" scroll_x=", value});
        break;
      case ax::mojom::IntAttribute::kScrollXMin:
        base::StrAppend(&result, {" scroll_x_min=", value});
        break;
      case ax::mojom::IntAttribute::kScrollXMax:
        base::StrAppend(&result, {" scroll_x_max=", value});
        break;
      case ax::mojom::IntAttribute::kScrollY:
        base::StrAppend(&result, {" scroll_y=", value});
        break;
      case ax::mojom::IntAttribute::kScrollYMin:
        base::StrAppend(&result, {" scroll_y_min=", value});
        break;
      case ax::mojom::IntAttribute::kScrollYMax:
        base::StrAppend(&result, {" scroll_y_max=", value});
        break;
      case ax::mojom::IntAttribute::kHierarchicalLevel:
        base::StrAppend(&result, {" level=", value});
        break;
      case ax::mojom::IntAttribute::kTextSelStart:
        base::StrAppend(&result, {" sel_start=", value});
        break;
      case ax::mojom::IntAttribute::kTextSelEnd:
        base::StrAppend(&result, {" sel_end=", value});
        break;
      case ax::mojom::IntAttribute::kAriaColumnCount:
        base::StrAppend(&result, {" aria_column_count=", value});
        break;
      case ax::mojom::IntAttribute::kAriaCellColumnIndex:
        base::StrAppend(&result, {" aria_cell_column_index=", value});
        break;
      case ax::mojom::IntAttribute::kAriaCellColumnSpan:
        base::StrAppend(&result, {" aria_cell_column_span=", value});
        break;
      case ax::mojom::IntAttribute::kAriaRowCount:
        base::StrAppend(&result, {" aria_row_count=", value});
        break;
      case ax::mojom::IntAttribute::kAriaCellRowIndex:
        base::StrAppend(&result, {" aria_cell_row_index=", value});
        break;
      case ax::mojom::IntAttribute::kAriaCellRowSpan:
        base::StrAppend(&result, {" aria_cell_row_span=", value});
        break;
      case ax::mojom::IntAttribute::kTableRowCount:
        base::StrAppend(&result, {" rows=", value});
        break;
      case ax::mojom::IntAttribute::kTableColumnCount:
        base::StrAppend(&result, {" cols=", value});
        break;
      case ax::mojom::IntAttribute::kTableCellColumnIndex:
        base::StrAppend(&result, {" col=", value});
        break;
      case ax::mojom::IntAttribute::kTableCellRowIndex:
        base::StrAppend(&result, {" row=", value});
        break;
      case ax::mojom::IntAttribute::kTableCellColumnSpan:
        base::StrAppend(&result, {" colspan=", value});
        break;
      case ax::mojom::IntAttribute::kTableCellRowSpan:
        base::StrAppend(&result, {" rowspan=", value});
        break;
      case ax::mojom::IntAttribute::kTableColumnHeaderId:
        base::StrAppend(&result, {" column_header_id=", value});
        break;
      case ax::mojom::IntAttribute::kTableColumnIndex:
        base::StrAppend(&result, {" column_index=", value});
        break;
      case ax::mojom::IntAttribute::kTableHeaderIdDeprecated:
        base::StrAppend(&result, {" header_id=", value});
        break;
      case ax::mojom::IntAttribute::kTableRowHeaderId:
        base::StrAppend(&result, {" row_header_id=", value});
        break;
      case ax::mojom::IntAttribute::kTableRowIndex:
        base::StrAppend(&result, {" row_index=", value});
        break;
      case ax::mojom::IntAttribute::kSortDirection:
        switch (static_cast<ax::mojom::SortDirection>(int_value)) {
          case ax::mojom::SortDirection::kUnsorted:
            result += " sort_direction=none";
            break;
          case ax::mojom::SortDirection::kAscending:
            result += " sort_direction=ascending";
            break;
          case ax::mojom::SortDirection::kDescending:
            result += " sort_direction=descending";
            break;
          case ax::mojom::SortDirection::kOther:
            result += " sort_direction=other";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kNameFrom:
        // Already provided in default (non-verbose) section above.
        break;
      case ax::mojom::IntAttribute::kDescriptionFrom:
        base::StrAppend(
            &result,
            {" description_from=",
             ui::ToString(static_cast<ax::mojom::DescriptionFrom>(int_value))});
        break;
      case ax::mojom::IntAttribute::kDetailsFrom:
        base::StrAppend(
            &result,
            {" details_from=",
             ui::ToString(static_cast<ax::mojom::DetailsFrom>(int_value))});
        break;
      case ax::mojom::IntAttribute::kActivedescendantId:
        base::StrAppend(&result, {" activedescendant=", value});
        break;
      case ax::mojom::IntAttribute::kErrormessageIdDeprecated:
        base::StrAppend(&result, {" errormessage=", value});
        break;
      case ax::mojom::IntAttribute::kInPageLinkTargetId:
        base::StrAppend(&result, {" in_page_link_target_id=", value});
        break;
      case ax::mojom::IntAttribute::kMemberOfId:
        base::StrAppend(&result, {" member_of_id=", value});
        break;
      case ax::mojom::IntAttribute::kNextOnLineId:
        base::StrAppend(&result, {" next_on_line_id=", value});
        break;
      case ax::mojom::IntAttribute::kPopupForId:
        base::StrAppend(&result, {" popup_for_id=", value});
        break;
      case ax::mojom::IntAttribute::kPreviousOnLineId:
        base::StrAppend(&result, {" previous_on_line_id=", value});
        break;
      case ax::mojom::IntAttribute::kColorValue:
        result += base::StringPrintf(" color_value=&%X", int_value);
        break;
      case ax::mojom::IntAttribute::kAriaCurrentState:
        switch (static_cast<ax::mojom::AriaCurrentState>(int_value)) {
          case ax::mojom::AriaCurrentState::kFalse:
            result += " aria_current_state=false";
            break;
          case ax::mojom::AriaCurrentState::kTrue:
            result += " aria_current_state=true";
            break;
          case ax::mojom::AriaCurrentState::kPage:
            result += " aria_current_state=page";
            break;
          case ax::mojom::AriaCurrentState::kStep:
            result += " aria_current_state=step";
            break;
          case ax::mojom::AriaCurrentState::kLocation:
            result += " aria_current_state=location";
            break;
          case ax::mojom::AriaCurrentState::kDate:
            result += " aria_current_state=date";
            break;
          case ax::mojom::AriaCurrentState::kTime:
            result += " aria_current_state=time";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kBackgroundColor:
        result += base::StringPrintf(" background_color=&%X", int_value);
        break;
      case ax::mojom::IntAttribute::kColor:
        result += base::StringPrintf(" color=&%X", int_value);
        break;
      case ax::mojom::IntAttribute::kListStyle:
        switch (static_cast<ax::mojom::ListStyle>(int_value)) {
          case ax::mojom::ListStyle::kCircle:
            result += " list_style=circle";
            break;
          case ax::mojom::ListStyle::kDisc:
            result += " list_style=disc";
            break;
          case ax::mojom::ListStyle::kImage:
            result += " list_style=image";
            break;
          case ax::mojom::ListStyle::kNumeric:
            result += " list_style=numeric";
            break;
          case ax::mojom::ListStyle::kOther:
            result += " list_style=other";
            break;
          case ax::mojom::ListStyle::kSquare:
            result += " list_style=square";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kTextAlign:
        base::StrAppend(
            &result,
            {" text_align=",
             ui::ToString(static_cast<ax::mojom::TextAlign>(int_value))});
        break;
      case ax::mojom::IntAttribute::kTextDirection:
        switch (static_cast<ax::mojom::WritingDirection>(int_value)) {
          case ax::mojom::WritingDirection::kLtr:
            result += " text_direction=ltr";
            break;
          case ax::mojom::WritingDirection::kRtl:
            result += " text_direction=rtl";
            break;
          case ax::mojom::WritingDirection::kTtb:
            result += " text_direction=ttb";
            break;
          case ax::mojom::WritingDirection::kBtt:
            result += " text_direction=btt";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kTextPosition:
        switch (static_cast<ax::mojom::TextPosition>(int_value)) {
          case ax::mojom::TextPosition::kNone:
            result += " text_position=none";
            break;
          case ax::mojom::TextPosition::kSubscript:
            result += " text_position=subscript";
            break;
          case ax::mojom::TextPosition::kSuperscript:
            result += " text_position=superscript";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kTextStyle: {
        std::vector<std::string_view> text_styles;
        if (HasTextStyle(ax::mojom::TextStyle::kBold))
          text_styles.push_back("bold");
        if (HasTextStyle(ax::mojom::TextStyle::kItalic))
          text_styles.push_back("italic");
        if (HasTextStyle(ax::mojom::TextStyle::kUnderline))
          text_styles.push_back("underline");
        if (HasTextStyle(ax::mojom::TextStyle::kLineThrough))
          text_styles.push_back("line-through,");
        if (HasTextStyle(ax::mojom::TextStyle::kOverline))
          text_styles.push_back("overline");
        result += base::JoinString(text_styles, ",");
        break;
      }
      case ax::mojom::IntAttribute::kTextOverlineStyle:
        base::StrAppend(
            &result, {" text_overline_style=",
                      ui::ToString(static_cast<ax::mojom::TextDecorationStyle>(
                          int_value))});
        break;
      case ax::mojom::IntAttribute::kTextStrikethroughStyle:
        base::StrAppend(
            &result, {" text_strikethrough_style=",
                      ui::ToString(static_cast<ax::mojom::TextDecorationStyle>(
                          int_value))});
        break;
      case ax::mojom::IntAttribute::kTextUnderlineStyle:
        base::StrAppend(
            &result, {" text_underline_style=",
                      ui::ToString(static_cast<ax::mojom::TextDecorationStyle>(
                          int_value))});
        break;
      case ax::mojom::IntAttribute::kSetSize:
        base::StrAppend(&result, {" setsize=", value});
        break;
      case ax::mojom::IntAttribute::kPosInSet:
        base::StrAppend(&result, {" posinset=", value});
        break;
      case ax::mojom::IntAttribute::kHasPopup:
        switch (static_cast<ax::mojom::HasPopup>(int_value)) {
          case ax::mojom::HasPopup::kTrue:
            result += " haspopup=true";
            break;
          case ax::mojom::HasPopup::kMenu:
            result += " haspopup=menu";
            break;
          case ax::mojom::HasPopup::kListbox:
            result += " haspopup=listbox";
            break;
          case ax::mojom::HasPopup::kTree:
            result += " haspopup=tree";
            break;
          case ax::mojom::HasPopup::kGrid:
            result += " haspopup=grid";
            break;
          case ax::mojom::HasPopup::kDialog:
            result += " haspopup=dialog";
            break;
          case ax::mojom::HasPopup::kFalse:
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kIsPopup:
        switch (static_cast<ax::mojom::IsPopup>(int_value)) {
          case ax::mojom::IsPopup::kNone:
            break;
          case ax::mojom::IsPopup::kAuto:
            result += " ispopup=auto";
            break;
          case ax::mojom::IsPopup::kHint:
            result += " ispopup=hint";
            break;
          case ax::mojom::IsPopup::kManual:
            result += " ispopup=manual";
            break;
        }
        break;
      case ax::mojom::IntAttribute::kInvalidState:
        switch (static_cast<ax::mojom::InvalidState>(int_value)) {
          case ax::mojom::InvalidState::kFalse:
            result += " invalid_state=false";
            break;
          case ax::mojom::InvalidState::kTrue:
            result += " invalid_state=true";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kCheckedState:
        switch (static_cast<ax::mojom::CheckedState>(int_value)) {
          case ax::mojom::CheckedState::kFalse:
            result += " checked_state=false";
            break;
          case ax::mojom::CheckedState::kTrue:
            result += " checked_state=true";
            break;
          case ax::mojom::CheckedState::kMixed:
            result += " checked_state=mixed";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kRestriction:
        switch (static_cast<ax::mojom::Restriction>(int_value)) {
          case ax::mojom::Restriction::kReadOnly:
            result += " restriction=readonly";
            break;
          case ax::mojom::Restriction::kDisabled:
            result += " restriction=disabled";
            break;
          default:
            break;
        }
        break;
      case ax::mojom::IntAttribute::kNextFocusId:
        base::StrAppend(&result, {" next_focus_id=", value});
        break;
      case ax::mojom::IntAttribute::kPreviousFocusId:
        base::StrAppend(&result, {" previous_focus_id=", value});
        break;
      case ax::mojom::IntAttribute::kNextWindowFocusId:
        base::StrAppend(&result, {" next_window_focus_id=", value});
        break;
      case ax::mojom::IntAttribute::kPreviousWindowFocusId:
        base::StrAppend(&result, {" previous_window_focus_id=", value});
        break;
      case ax::mojom::IntAttribute::kImageAnnotationStatus:
        base::StrAppend(
            &result,
            {" image_annotation_status=",
             ui::ToString(
                 static_cast<ax::mojom::ImageAnnotationStatus>(int_value))});
        break;
      case ax::mojom::IntAttribute::kDropeffectDeprecated:
        base::StrAppend(&result, {" dropeffect=", value});
        break;
      case ax::mojom::IntAttribute::kDOMNodeIdDeprecated:
        break;
      case ax::mojom::IntAttribute::kAriaNotificationInterruptDeprecated:
        base::StrAppend(
            &result,
            {" aria_notification_interrupt=",
             ui::ToString(static_cast<ax::mojom::AriaNotificationInterrupt>(
                 int_value))});
        break;
      case ax::mojom::IntAttribute::kAriaNotificationPriorityDeprecated:
        base::StrAppend(
            &result,
            {" aria_notification_priority=",
             ui::ToString(
                 static_cast<ax::mojom::AriaNotificationPriority>(int_value))});
        break;
      case ax::mojom::IntAttribute::kMaxLength:
        base::StrAppend(&result, {" maxlength=", value});
        break;
      case ax::mojom::IntAttribute::kPaintOrder:
        base::StrAppend(&result, {" paintorder=", value});
        break;
      case ax::mojom::IntAttribute::kCommittedTextLength:
        base::StrAppend(&result, {" committed_text_length=", value});
        break;
      case ax::mojom::IntAttribute::kNone:
        break;
    }
  }

  for (const auto& [attribute, value] : string_attributes) {
    switch (attribute) {
      case ax::mojom::StringAttribute::kAccessKey:
        base::StrAppend(&result, {" access_key=", value});
        break;
      case ax::mojom::StringAttribute::kAppId:
        base::StrAppend(&result,
                        {" app_id=", std::string_view(value).substr(0, 8)});
        break;
      case ax::mojom::StringAttribute::kAriaCellColumnIndexText:
        base::StrAppend(&result, {" aria_cell_column_index_text=", value});
        break;
      case ax::mojom::StringAttribute::kAriaCellRowIndexText:
        base::StrAppend(&result, {" aria_cell_row_index_text=", value});
        break;
      case ax::mojom::StringAttribute::kAriaInvalidValueDeprecated:
        base::StrAppend(&result, {" aria_invalid_value=", value});
        break;
      case ax::mojom::StringAttribute::kAriaBrailleLabel:
        base::StrAppend(&result, {" aria_braille_label=", value});
        break;
      case ax::mojom::StringAttribute::kAriaBrailleRoleDescription:
        base::StrAppend(&result, {" aria_braille_role_description=", value});
        break;
      case ax::mojom::StringAttribute::kAriaNotificationAnnouncementDeprecated:
        base::StrAppend(&result, {" aria_notification_announcement=", value});
        break;
      case ax::mojom::StringAttribute::kAriaNotificationIdDeprecated:
        base::StrAppend(&result, {" aria_notification_id=", value});
        break;
      case ax::mojom::StringAttribute::kCanvasAnnotation:
        base::StrAppend(&result, {" canvas_annotation=", value});
        break;
      case ax::mojom::StringAttribute::kCheckedStateDescription:
        base::StrAppend(&result, {" checked_state_description=", value});
        break;
      case ax::mojom::StringAttribute::kAutoComplete:
        base::StrAppend(&result, {" autocomplete=", value});
        break;
      case ax::mojom::StringAttribute::kChildTreeId:
        // This is covered by has_child_tree above. The exact value of the
        // child tree is not added to the string as it varies, and adding it
        // would cause test failures.
        break;
      case ax::mojom::StringAttribute::kChildTreeNodeAppId:
        base::StrAppend(&result, {" child_tree_node_app_id=",
                                  std::string_view(value).substr(0, 8)});
        break;
      case ax::mojom::StringAttribute::kDateTime:
        base::StrAppend(&result, {" datetime=", value});
        break;
      case ax::mojom::StringAttribute::kDescription:
        base::StrAppend(&result, {" description=", value});
        break;
      case ax::mojom::StringAttribute::kDisplay:
        break;
      case ax::mojom::StringAttribute::kDoDefaultLabel:
        base::StrAppend(&result, {" doDefaultLabel=", value});
        break;
      case ax::mojom::StringAttribute::kFontFamily:
        base::StrAppend(&result, {" font-family=", value});
        break;
      case ax::mojom::StringAttribute::kImageAnnotation:
        base::StrAppend(&result, {" image_annotation=", value});
        break;
      case ax::mojom::StringAttribute::kImageDataUrl:
        base::StrAppend(
            &result,
            {" image_data_url=(",
             base::NumberToString(static_cast<int>(value.size())), " bytes)"});
        break;
      case ax::mojom::StringAttribute::kInputType:
        base::StrAppend(&result, {" input_type=", value});
        break;
      case ax::mojom::StringAttribute::kKeyShortcuts:
        base::StrAppend(&result, {" key_shortcuts=", value});
        break;
      case ax::mojom::StringAttribute::kLanguage:
        base::StrAppend(&result, {" language=", value});
        break;
      case ax::mojom::StringAttribute::kLinkTarget:
        base::StrAppend(&result, {" link_target=", value});
        break;
      case ax::mojom::StringAttribute::kLiveRelevant:
        base::StrAppend(&result, {" relevant=", value});
        break;
      case ax::mojom::StringAttribute::kLiveStatus:
        base::StrAppend(&result, {" live=", value});
        break;
      case ax::mojom::StringAttribute::kContainerLiveRelevant:
        base::StrAppend(&result, {" container_relevant=", value});
        break;
      case ax::mojom::StringAttribute::kContainerLiveStatus:
        base::StrAppend(&result, {" container_live=", value});
        break;
      case ax::mojom::StringAttribute::kMathArg:
        base::StrAppend(&result, {" math_arg=", value});
        break;
      case ax::mojom::StringAttribute::kMathContent:
        base::StrAppend(&result, {" math_content=", value});
        break;
      case ax::mojom::StringAttribute::kMathIntent:
        base::StrAppend(&result, {" math_intent=", value});
        break;
      case ax::mojom::StringAttribute::kPlaceholder:
        base::StrAppend(&result, {" placeholder=", value});
        break;
      case ax::mojom::StringAttribute::kRoleDescription:
        base::StrAppend(&result, {" role_description=", value});
        break;
      case ax::mojom::StringAttribute::kLongClickLabel:
        base::StrAppend(&result, {" longClickLabel=", value});
        break;
      case ax::mojom::StringAttribute::kTooltip:
        base::StrAppend(&result, {" tooltip=", value});
        break;
      case ax::mojom::StringAttribute::kValue:
        base::StrAppend(&result, {" value=", value});
        break;
      case ax::mojom::StringAttribute::kAriaValueText:
        base::StrAppend(&result, {" aria_valuetext=", value});
        break;
      case ax::mojom::StringAttribute::kVirtualContentDeprecated:
        base::StrAppend(&result, {" virtual_content=", value});
        break;
      case ax::mojom::StringAttribute::kClassName:
      case ax::mojom::StringAttribute::kHtmlId:
      case ax::mojom::StringAttribute::kHtmlInputName:
      case ax::mojom::StringAttribute::kHtmlTag:
      case ax::mojom::StringAttribute::kRole:
      case ax::mojom::StringAttribute::kUrl:
      case ax::mojom::StringAttribute::kName:
        // Already provided in default (non-verbose) section above.
        break;
      case ax::mojom::StringAttribute::kNone:
        break;
    }
  }

  for (const auto [attribute, float_value] : float_attributes) {
    std::string value = base::NumberToString(float_value);
    switch (attribute) {
      case ax::mojom::FloatAttribute::kValueForRange:
        base::StrAppend(&result, {" value_for_range=", value});
        break;
      case ax::mojom::FloatAttribute::kMaxValueForRange:
        base::StrAppend(&result, {" max_value=", value});
        break;
      case ax::mojom::FloatAttribute::kMinValueForRange:
        base::StrAppend(&result, {" min_value=", value});
        break;
      case ax::mojom::FloatAttribute::kStepValueForRange:
        base::StrAppend(&result, {" step_value=", value});
        break;
      case ax::mojom::FloatAttribute::kFontSize:
        base::StrAppend(&result, {" font_size=", value});
        break;
      case ax::mojom::FloatAttribute::kFontWeight:
        base::StrAppend(&result, {" font_weight=", value});
        break;
      case ax::mojom::FloatAttribute::kTextIndent:
        base::StrAppend(&result, {" text_indent=", value});
        break;
      case ax::mojom::FloatAttribute::kChildTreeScale:
        base::StrAppend(&result, {" child_tree_scale=", value});
        break;
      case ax::mojom::FloatAttribute::kNone:
        break;
    }
  }

  auto process_bool_attribute = [&result](ax::mojom::BoolAttribute attr,
                                          bool bool_value) {
    std::string value = base::ToString(bool_value);
    switch (attr) {
      case ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot:
        base::StrAppend(&result, {" non_atomic_text_field_root=", value});
        break;
      case ax::mojom::BoolAttribute::kLiveAtomic:
        base::StrAppend(&result, {" atomic=", value});
        break;
      case ax::mojom::BoolAttribute::kBusy:
        // Already provided in default (non-verbose) section above.
        break;
      case ax::mojom::BoolAttribute::kContainerLiveAtomic:
        base::StrAppend(&result, {" container_atomic=", value});
        break;
      case ax::mojom::BoolAttribute::kContainerLiveBusy:
        base::StrAppend(&result, {" container_busy=", value});
        break;
      case ax::mojom::BoolAttribute::kUpdateLocationOnlyDeprecated:
        base::StrAppend(&result, {" update_location_only=", value});
        break;
      case ax::mojom::BoolAttribute::kCanvasHasFallback:
        base::StrAppend(&result, {" has_fallback=", value});
        break;
      case ax::mojom::BoolAttribute::kModal:
        base::StrAppend(&result, {" modal=", value});
        break;
      case ax::mojom::BoolAttribute::kScrollable:
        base::StrAppend(&result, {" scrollable=", value});
        break;
      case ax::mojom::BoolAttribute::kClickable:
        base::StrAppend(&result, {" clickable=", value});
        break;
      case ax::mojom::BoolAttribute::kClipsChildren:
        // Already provided in default (non-verbose) section above.
        break;
      case ax::mojom::BoolAttribute::kNotUserSelectableStyle:
        base::StrAppend(&result, {" not_user_selectable=", value});
        break;
      case ax::mojom::BoolAttribute::kSelected:
        base::StrAppend(&result, {" selected=", value});
        break;
      case ax::mojom::BoolAttribute::kSelectedFromFocus:
        base::StrAppend(&result, {" selected_from_focus=", value});
        break;
      case ax::mojom::BoolAttribute::kSupportsTextLocation:
        base::StrAppend(&result, {" supports_text_location=", value});
        break;
      case ax::mojom::BoolAttribute::kGrabbedDeprecated:
        base::StrAppend(&result, {" grabbed=", value});
        break;
      case ax::mojom::BoolAttribute::kIsLineBreakingObject:
        base::StrAppend(&result, {" is_line_breaking_object=", value});
        break;
      case ax::mojom::BoolAttribute::kIsPageBreakingObject:
        base::StrAppend(&result, {" is_page_breaking_object=", value});
        break;
      case ax::mojom::BoolAttribute::kHasAriaAttribute:
        base::StrAppend(&result, {" has_aria_attribute=", value});
        break;
      case ax::mojom::BoolAttribute::kTouchPassthroughDeprecated:
        base::StrAppend(&result, {" touch_passthrough=", value});
        break;
      case ax::mojom::BoolAttribute::kLongClickable:
        base::StrAppend(&result, {" long_clickable=", value});
        break;
      case ax::mojom::BoolAttribute::kHasHiddenOffscreenNodes:
        base::StrAppend(&result, {" has_hidden_nodes=", value});
        break;
      case ax::mojom::BoolAttribute::kHasComposition:
        base::StrAppend(&result, {" has_composition=", value});
        break;
      case ax::mojom::BoolAttribute::kTextSuggestionSelectedByIME:
        base::StrAppend(&result, {" text_suggestion_selected_by_ime=", value});
        break;
      case ax::mojom::BoolAttribute::kNone:
        break;
    }
  };

  bool_attributes.ForEach(process_bool_attribute);

  for (const auto& [attribute, values] : intlist_attributes) {
    switch (attribute) {
      case ax::mojom::IntListAttribute::kNone:
        break;
      case ax::mojom::IntListAttribute::kIndirectChildIds:
        base::StrAppend(&result,
                        {" indirect_child_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kActionsIds:
        base::StrAppend(&result, {" actions_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kControlsIds:
        base::StrAppend(&result, {" controls_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kDetailsIds:
        base::StrAppend(&result, {" details_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kDescribedbyIds:
        base::StrAppend(&result,
                        {" describedby_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kErrormessageIds:
        base::StrAppend(&result,
                        {" errormessage_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kFlowtoIds:
        base::StrAppend(&result, {" flowto_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kLabelledbyIds:
        base::StrAppend(&result,
                        {" labelledby_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kRadioGroupIds:
        base::StrAppend(&result,
                        {" radio_group_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kMarkerTypes: {
        std::string types_str = VectorToString(values, [](const int32_t type) {
          if (type == static_cast<int32_t>(ax::mojom::MarkerType::kNone)) {
            return std::string();
          }

          std::vector<std::string_view> type_strs;
          if (type & static_cast<int32_t>(ax::mojom::MarkerType::kSpelling)) {
            type_strs.push_back("spelling");
          }
          if (type & static_cast<int32_t>(ax::mojom::MarkerType::kGrammar)) {
            type_strs.push_back("grammar");
          }
          if (type & static_cast<int32_t>(ax::mojom::MarkerType::kHighlight)) {
            type_strs.push_back("highlight");
          }
          if (type & static_cast<int32_t>(ax::mojom::MarkerType::kTextMatch)) {
            type_strs.push_back("text_match");
          }
          if (type &
              static_cast<int32_t>(ax::mojom::MarkerType::kActiveSuggestion)) {
            type_strs.push_back("active_suggestion");
          }
          if (type & static_cast<int32_t>(ax::mojom::MarkerType::kSuggestion)) {
            type_strs.push_back("suggestion");
          }

          return base::JoinString(type_strs, "&");
        });

        if (!types_str.empty()) {
          base::StrAppend(&result, {" marker_types=", types_str});
        }

        break;
      }
      case ax::mojom::IntListAttribute::kMarkerStarts:
        base::StrAppend(&result,
                        {" marker_starts=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kMarkerEnds:
        base::StrAppend(&result, {" marker_ends=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kHighlightTypes: {
        std::string highlight_types_str =
            VectorToString(values, [](const int32_t highlight_type) {
              if (static_cast<ax::mojom::HighlightType>(highlight_type) ==
                  ax::mojom::HighlightType::kNone) {
                return "";
              }
              return ui::ToString(
                  static_cast<ax::mojom::HighlightType>(highlight_type));
            });

        if (!highlight_types_str.empty()) {
          base::StrAppend(&result, {" highlight_types=", highlight_types_str});
        }
        break;
      }
      case ax::mojom::IntListAttribute::kCaretBounds:
        base::StrAppend(&result, {" caret_bounds=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kCharacterOffsets:
        base::StrAppend(&result,
                        {" character_offsets=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kLineStarts:
        base::StrAppend(&result,
                        {" line_start_offsets=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kLineEnds:
        base::StrAppend(&result,
                        {" line_end_offsets=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kSentenceStarts:
        base::StrAppend(
            &result, {" sentence_start_offsets=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kSentenceEnds:
        base::StrAppend(&result,
                        {" sentence_end_offsets=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kWordStarts:
        base::StrAppend(&result, {" word_starts=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kWordEnds:
        base::StrAppend(&result, {" word_ends=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kCustomActionIds:
        base::StrAppend(&result,
                        {" custom_action_ids=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kTextOperationStartOffsets:
        base::StrAppend(&result, {" text_operation_start_offsets=",
                                  IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kTextOperationEndOffsets:
        base::StrAppend(&result, {" text_operation_end_offsets=",
                                  IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kTextOperationStartAnchorIds:
        base::StrAppend(&result, {" text_operation_start_anchor_ids=",
                                  IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kTextOperationEndAnchorIds:
        base::StrAppend(&result, {" text_operation_end_anchor_ids=",
                                  IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kTextOperations:
        base::StrAppend(&result,
                        {" text_operations=", IntVectorToString(values)});
        break;
      case ax::mojom::IntListAttribute::kAriaNotificationInterruptProperties:
        base::StrAppend(
            &result, {" aria_notification_interrupt_properties=",
                      VectorToString(values, [](int32_t interrupt) {
                        return ui::ToString(
                            static_cast<ax::mojom::AriaNotificationInterrupt>(
                                interrupt));
                      })});
        break;
      case ax::mojom::IntListAttribute::kAriaNotificationPriorityProperties:
        base::StrAppend(
            &result,
            {" aria_notification_priority_properties=",
             VectorToString(values, [](int32_t priority) {
               return ui::ToString(
                   static_cast<ax::mojom::AriaNotificationPriority>(priority));
             })});
        break;
    }
  }

  for (const auto& [attribute, values] : stringlist_attributes) {
    switch (attribute) {
      case ax::mojom::StringListAttribute::kAriaNotificationAnnouncements:
        base::StrAppend(&result, {" aria_notification_announcements=",
                                  base::JoinString(values, ",")});
        break;
      case ax::mojom::StringListAttribute::kAriaNotificationTypes:
        base::StrAppend(&result, {" aria_notification_types=",
                                  base::JoinString(values, ",")});
        break;
      case ax::mojom::StringListAttribute::kCustomActionDescriptions:
        base::StrAppend(&result, {" custom_action_descriptions=",
                                  base::JoinString(values, ",")});
        break;
      case ax::mojom::StringListAttribute::kTextOperationReplacementStrings:
        base::StrAppend(&result, {" text_operation_replacement_strings=",
                                  base::JoinString(values, ",")});
        break;
      case ax::mojom::StringListAttribute::kNone:
        break;
    }
  }

  for (const auto& [name, value] : html_attributes) {
    base::StrAppend(&result, {" ", name, "=", value});
  }

  if (actions) {
    base::StrAppend(&result, {" actions=", ActionsBitfieldToString(actions)});
  }

  return result;
}

size_t AXNodeData::ByteSize() const {
  // Simple fields.
  size_t total_size = sizeof(id) + sizeof(role) + sizeof(state) +
                      sizeof(actions) + sizeof(relative_bounds);

  AXNodeDataSize node_data_size;
  AccumulateSize(node_data_size);
  total_size += node_data_size.ByteSize();
  return total_size;
}

void AXNodeData::AccumulateSize(
    AXNodeData::AXNodeDataSize& node_data_size) const {
  node_data_size.int_attribute_size +=
      int_attributes.size() *
      (sizeof(ax::mojom::IntAttribute) + sizeof(int32_t));
  node_data_size.float_attribute_size +=
      float_attributes.size() *
      (sizeof(ax::mojom::FloatAttribute) + sizeof(float));
  node_data_size.bool_attribute_size += sizeof(bool_attributes);
  node_data_size.child_ids_size = child_ids.size() * sizeof(int32_t);

  for (const auto& [_, str] : string_attributes) {
    node_data_size.string_attribute_size +=
        sizeof(ax::mojom::StringAttribute) + str.size() * sizeof(char);
  }

  for (const auto& [_, values] : intlist_attributes) {
    node_data_size.int_list_attribute_size +=
        sizeof(ax::mojom::IntListAttribute) + values.size() * sizeof(int32_t);
  }

  for (const auto& [_, values] : stringlist_attributes) {
    node_data_size.string_list_attribute_size +=
        sizeof(ax::mojom::StringListAttribute);
    for (const auto& value : values) {
      node_data_size.string_list_attribute_size += value.size() * sizeof(char);
    }
  }

  for (const auto& [name, value] : html_attributes) {
    node_data_size.html_attribute_size +=
        name.size() * sizeof(char) + value.size() * sizeof(char);
  }
}

size_t AXNodeData::AXNodeDataSize::ByteSize() const {
  return int_attribute_size + float_attribute_size + bool_attribute_size +
         string_attribute_size + int_list_attribute_size +
         string_list_attribute_size + html_attribute_size + child_ids_size;
}

}  // namespace ui
