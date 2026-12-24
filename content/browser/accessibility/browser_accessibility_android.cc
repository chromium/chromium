// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/accessibility/browser_accessibility_android.h"

#include <algorithm>
#include <string_view>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/to_vector.h"
#include "base/debug/alias.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/break_iterator.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#include "content/common/features.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/android/accessibility_state.h"
#include "ui/accessibility/ax_assistant_structure.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_selection.h"
#include "ui/accessibility/platform/ax_android_constants.h"
#include "ui/accessibility/platform/ax_style_data.h"
#include "ui/accessibility/platform/ax_unique_id.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/strings/grit/auto_image_annotation_strings.h"
#include "ui/strings/grit/ax_strings.h"

namespace {

// These are enums from android.text.InputType in Java:
enum {
  ANDROID_TEXT_INPUTTYPE_TYPE_NULL = 0,
  ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME = 0x4,
  ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME_DATE = 0x14,
  ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME_TIME = 0x24,
  ANDROID_TEXT_INPUTTYPE_TYPE_NUMBER = 0x2,
  ANDROID_TEXT_INPUTTYPE_TYPE_PHONE = 0x3,
  ANDROID_TEXT_INPUTTYPE_TYPE_TEXT = 0x1,
  ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_URI = 0x11,
  ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_WEB_EDIT_TEXT = 0xa1,
  ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_WEB_EMAIL = 0xd1,
  ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_WEB_PASSWORD = 0xe1
};

// These are enums from android.view.View in Java:
enum {
  ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_NONE = 0,
  ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_POLITE = 1,
  ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_ASSERTIVE = 2
};

// These are enums from android.view.accessibility.AccessibilityNodeInfo in
// Java:
enum {
  ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_UNDEFINED = 0,
  ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_COLLAPSED = 1,
  ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_PARTIAL = 2,
  ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_FULL = 3,
};

// These are enums from
// android.view.accessibility.AccessibilityNodeInfo.RangeInfo in Java:
enum { ANDROID_VIEW_ACCESSIBILITY_RANGE_TYPE_FLOAT = 1 };

// These define reasons a node may be marked as clickable and provide a
// relative score to AT. Higher means more likely to be the clickable node.
enum {
  kNotClickable = 0,
  kHasClickAncestor = 100,
  kHasClickListener = 200,
  kHasClickListenerAndIsControl = 300
};

// These are enums from
// android.view.accessibility.AccessibilityNodeInfo.CollectionInfo in Java:
enum {
  ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_NONE = 0,
  ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_SINGLE = 1,
  ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_MULTIPLE = 2,
};

// These are enums from
// android.view.accessibility.AccessibilityNodeInfo.CheckedState in Java:
enum {
  ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_FALSE = 0,
  ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_TRUE = 1,
  ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_PARTIAL = 2,
};

using AXStyleData = ui::AXStyleData;

using UniqueIdMap =
    absl::flat_hash_map<int32_t, content::BrowserAccessibilityAndroid*>;
using LeafMap =
    absl::flat_hash_map<const content::BrowserAccessibilityAndroid*, bool>;

// Map from each AXPlatformNode's unique id to its instance.
UniqueIdMap& GetUniqueIdMap() {
  static base::NoDestructor<UniqueIdMap> unique_id_map;
  return *unique_id_map;
}

// Map from BrowserAccessibilityAndroid nodes to whether they qualify as a
// "leaf". Must be cleared on any tree mutation.
LeafMap& GetLeafMap() {
  static base::NoDestructor<LeafMap> leaf_map;
  return *leaf_map;
}

// Blink inserts non-breaking spaces (`u'\u00A0'`) at trailing and consecutive
// space boundaries in `contenteditable` and converts them back to ASCII spaces
// (`u' '`) on subsequent edits. Treat both as equivalent when diffing text
// changes so normalization is not announced as replacing a space.
bool AreCharactersEquivalentForTextDiff(char16_t a, char16_t b) {
  if (a == b) {
    return true;
  }
  constexpr char16_t kNbsp = u'\u00A0';
  return (a == u' ' && b == kNbsp) || (a == kNbsp && b == u' ');
}

bool AreSpansEquivalentForTextDiff(std::u16string_view a,
                                   size_t a_offset,
                                   std::u16string_view b,
                                   size_t b_offset,
                                   size_t length) {
  CHECK_LE(a_offset, a.length());
  CHECK_LE(length, a.length() - a_offset);
  CHECK_LE(b_offset, b.length());
  CHECK_LE(length, b.length() - b_offset);
  for (size_t i = 0; i < length; ++i) {
    if (!AreCharactersEquivalentForTextDiff(a[a_offset + i], b[b_offset + i])) {
      return false;
    }
  }
  return true;
}

// Populates the computed style data from `node` into `style_data`.
// Non-opaque colors also are blended from ancestors.
void PopulateStyleData(const content::BrowserAccessibilityAndroid& node,
                       const std::u16string& parent_text,
                       const std::u16string& text,
                       AXStyleData* style_data) {
  if (!style_data) {
    return;
  }

  int start = parent_text.size();
  int end = start + text.size();

  if (node.IsTextField()) {
    std::vector<int> suggestion_starts;
    std::vector<int> suggestion_ends;
    node.GetSuggestions(&suggestion_starts, &suggestion_ends);
    CHECK_EQ(suggestion_starts.size(), suggestion_ends.size());
    for (size_t i = 0; i < suggestion_starts.size(); ++i) {
      // TODO: crbug.com/425974312 - Currently we don't retrieve the text of
      // each suggestion, so store a blank string for now.
      AXStyleData::AddRange(style_data->suggestions, std::u16string(),
                            start + suggestion_starts[i],
                            start + suggestion_ends[i]);
    }
  }

  if (ui::IsLink(node.GetRole())) {
    AXStyleData::AddRange(style_data->links, node.GetTargetUrl(), start, end);
  }

  if (node.GetRole() == ax::mojom::Role::kStaticText ||
      node.IsAtomicTextField()) {
    if (node.HasFloatAttribute(ax::mojom::FloatAttribute::kFontSize)) {
      // Zero font size is valid in CSS, which makes the text invisible.
      if (float size = node.GetTextSize(); size >= 0) {
        AXStyleData::AddRange(style_data->text_sizes, size, start, end);
      }
    }
    if (node.GetTextStyle() != 0) {
      // GetTextStyle returns a bit field shifted by ax::mojom::TextStyle enum
      // values, so we need to parse out the individual enum values. See:
      // https://source.chromium.org/chromium/chromium/src/+/main:ui/accessibility/ax_node_data.cc?q=HasTextStyle
      for (int i = static_cast<int>(ax::mojom::TextStyle::kMinValue);
           i <= static_cast<int>(ax::mojom::TextStyle::kMaxValue); ++i) {
        ax::mojom::TextStyle style = static_cast<ax::mojom::TextStyle>(i);
        if (style != ax::mojom::TextStyle::kNone && node.HasTextStyle(style)) {
          AXStyleData::AddRange(style_data->text_styles, style, start, end);
        }
      }
    }
    if (auto pos = static_cast<ax::mojom::TextPosition>(node.GetTextPosition());
        pos != ax::mojom::TextPosition::kNone) {
      AXStyleData::AddRange(style_data->text_positions, pos, start, end);
    }
    // GetColor() gets the blended color.
    AXStyleData::AddRange(style_data->foreground_colors,
                          static_cast<int>(node.GetColor()), start, end);
    // GetBackgroundColor() gets blended background color.
    AXStyleData::AddRange(style_data->background_colors,
                          static_cast<int>(node.GetBackgroundColor()), start,
                          end);
    if (auto family = node.GetInheritedFontFamilyName(); !family.empty()) {
      AXStyleData::AddRange(style_data->font_families, std::move(family), start,
                            end);
    }
    // GetLanguage() gets the inherited language locale.
    if (auto lang = node.GetLanguage(); !lang.empty()) {
      AXStyleData::AddRange(style_data->locales, std::move(lang), start, end);
    }
  }
}

// Returns whether supplemental descriptions should be populated via the
// Android supplemental description API. Disabled when Samsung TalkBack is
// running because older versions of Samsung TalkBack do not consume this API.
bool ShouldPopulateSupplementalDescriptionApi() {
  return base::FeatureList::IsEnabled(
             features::kAccessibilityPopulateSupplementalDescriptionApi) &&
         !ui::AccessibilityState::IsSamsungTalkBackEnabled();
}

bool IsOptionOrMenuItem(ax::mojom::Role role) {
  return role == ax::mojom::Role::kListBoxOption ||
         role == ax::mojom::Role::kMenuListOption || ui::IsMenuItem(role);
}

// Returns whether `node` can drop its descendant children when its accessible
// name comes from contents, in order to avoid duplicate speech announcements.
bool CanDropChildrenWithNameFromContents(
    const content::BrowserAccessibilityAndroid& node) {
  return node.HasState(ax::mojom::State::kFocusable) ||
         node.GetRole() == ax::mojom::Role::kHeading ||
         IsOptionOrMenuItem(node.GetRole());
}

}  // namespace

namespace ui {
// static
std::unique_ptr<BrowserAccessibility> BrowserAccessibility::Create(
    AXNode* node) {
  return base::WrapUnique(new content::BrowserAccessibilityAndroid(node));
}
}  // namespace ui

namespace content {

// static
BrowserAccessibilityAndroid* BrowserAccessibilityAndroid::GetFromUniqueId(
    int32_t unique_id) {
  const UniqueIdMap& unique_ids = GetUniqueIdMap();
  auto iter = unique_ids.find(unique_id);
  if (iter != unique_ids.end()) {
    return iter->second;
  }

  return nullptr;
}

// static
void BrowserAccessibilityAndroid::ResetLeafCache() {
  GetLeafMap().clear();
}

BrowserAccessibilityAndroid::BrowserAccessibilityAndroid(ui::AXNode* node)
    : BrowserAccessibility(node) {
  GetUniqueIdMap()[GetUniqueId()] = this;
}

BrowserAccessibilityAndroid::~BrowserAccessibilityAndroid() {
  if (auto id = GetUniqueId()) {
    GetUniqueIdMap().erase(id);
  }
  GetLeafMap().erase(this);
}

std::u16string BrowserAccessibilityAndroid::GetLocalizedString(
    int message_id) const {
  return CHECK_DEREF(GetContentClient()).GetLocalizedString(message_id);
}

void BrowserAccessibilityAndroid::OnLocationChanged() {
  auto* manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(this->manager());
  manager->FireLocationChanged(this);
}

std::u16string
BrowserAccessibilityAndroid::GetLocalizedStringForImageAnnotationStatus(
    ax::mojom::ImageAnnotationStatus status) const {
  // Default to standard text, except for special case of eligible.
  if (status != ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation) {
    return BrowserAccessibility::GetLocalizedStringForImageAnnotationStatus(
        status);
  }

  return GetLocalizedString(IDS_AX_IMAGE_ELIGIBLE_FOR_ANNOTATION_ANDROID);
}

void BrowserAccessibilityAndroid::AppendTextToString(
    std::u16string extra_text,
    std::u16string* string) const {
  if (extra_text.empty()) {
    return;
  }

  if (string->empty()) {
    *string = std::move(extra_text);
    return;
  }

  base::StrAppend(string, {u", ", std::move(extra_text)});
}

bool BrowserAccessibilityAndroid::IsCheckable() const {
  return GetData().HasCheckedState();
}

bool BrowserAccessibilityAndroid::IsChecked() const {
  return GetData().GetCheckedState() == ax::mojom::CheckedState::kTrue;
}

bool BrowserAccessibilityAndroid::IsClickable() const {
  // If it has a custom default action verb except for
  // ax::mojom::DefaultActionVerb::kClickAncestor, it's definitely clickable.
  // ax::mojom::DefaultActionVerb::kClickAncestor is used when an element with
  // a click listener is present in its ancestry chain.
  if (HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb) &&
      (GetData().GetDefaultActionVerb() !=
       ax::mojom::DefaultActionVerb::kClickAncestor) &&
      (!base::FeatureList::IsEnabled(
          features::kAccessibilityRequestLayoutBasedActions) ||
      GetData().GetDefaultActionVerb() !=
       ax::mojom::DefaultActionVerb::kClickNotInHitTest)
      ) {
    return true;
  }

  if (GetHeadingLinkOrLinkHeading() != nullptr) {
    return true;
  }

  // Skip web areas, PDFs and iframes, they're focusable but not clickable.
  if (ui::IsIframe(GetRole()) || ui::IsPlatformDocument(GetRole())) {
    return false;
  }

  // Otherwise it's clickable if it's a control. We include disabled nodes
  // because TalkBack won't announce a control as disabled unless it's also
  // marked as clickable. In other words, Talkback wants to know if the control
  // might be clickable, if it wasn't disabled.
  return ui::IsControlOnAndroid(GetRole(), IsFocusable());
}

bool BrowserAccessibilityAndroid::IsCollapsed() const {
  return HasState(ax::mojom::State::kCollapsed);
}

bool BrowserAccessibilityAndroid::IsCollection() const {
  switch (GetRole()) {
    case ax::mojom::Role::kDescriptionList:
    case ax::mojom::Role::kList:
    case ax::mojom::Role::kListBox:
    case ax::mojom::Role::kTree:
    case ax::mojom::Role::kMenu:
    case ax::mojom::Role::kMenuBar:
    case ax::mojom::Role::kMenuListPopup:
    case ax::mojom::Role::kTabList:
      return true;
    default:
      return ui::IsTableLike(GetRole());
  }
}

bool BrowserAccessibilityAndroid::IsCollectionItem() const {
  switch (GetRole()) {
    case ax::mojom::Role::kListBoxOption:
    case ax::mojom::Role::kListItem:
    case ax::mojom::Role::kTerm:
    case ax::mojom::Role::kTreeItem:
    case ax::mojom::Role::kMenuItem:
    case ax::mojom::Role::kMenuItemCheckBox:
    case ax::mojom::Role::kMenuItemRadio:
    case ax::mojom::Role::kMenuListOption:
    case ax::mojom::Role::kTab:
      return true;
    default:
      return ui::IsCellOrTableHeader(GetRole());
  }
}

bool BrowserAccessibilityAndroid::IsContentInvalid() const {
  return HasIntAttribute(ax::mojom::IntAttribute::kInvalidState) &&
         GetData().GetInvalidState() != ax::mojom::InvalidState::kFalse;
}

bool BrowserAccessibilityAndroid::IsDisabledDescendant() const {
  // Iterate over parents and see if any are disabled.
  BrowserAccessibilityAndroid* parent =
      static_cast<BrowserAccessibilityAndroid*>(PlatformGetParent());
  while (parent != nullptr) {
    if (!parent->IsEnabled()) {
      return true;
    }
    parent =
        static_cast<BrowserAccessibilityAndroid*>(parent->PlatformGetParent());
  }

  return false;
}

bool BrowserAccessibilityAndroid::IsEnabled() const {
  switch (GetData().GetRestriction()) {
    case ax::mojom::Restriction::kNone:
      return true;
    case ax::mojom::Restriction::kReadOnly:
      // Mark applicable types as editable, not disabled.
      return ShouldExposeEditableValue();
    case ax::mojom::Restriction::kDisabled:
      return false;
  }

  NOTREACHED();
}

bool BrowserAccessibilityAndroid::IsEditable() const {
  switch (GetData().GetRestriction()) {
    case ax::mojom::Restriction::kNone:
      // Mark applicable types as editable.
      return ShouldExposeEditableValue();
    case ax::mojom::Restriction::kReadOnly:
    case ax::mojom::Restriction::kDisabled:
      return false;
  }

  NOTREACHED();
}

bool BrowserAccessibilityAndroid::IsExpanded() const {
  return HasState(ax::mojom::State::kExpanded);
}

bool BrowserAccessibilityAndroid::IsFocusable() const {
  // If it's an iframe element, only mark it as focusable if the element has an
  // explicit name. Otherwise mark it as not focusable to avoid the user landing
  // on empty container elements in the tree.
  if (ui::IsIframe(GetRole()) ||
      (ui::IsPlatformDocument(GetRole()) && PlatformGetParent())) {
    return HasStringAttribute(ax::mojom::StringAttribute::kName);
  }

  if (!BrowserAccessibility::IsFocusable()) {
    return false;
  }

  // Suppress focusability for generic container nodes that have no explicit
  // name and only contain collection/list items, to prevent TalkBack from
  // announcing them as 'Page.Page' when they wrap carousels/pagers.
  if (GetRole() == ax::mojom::Role::kGenericContainer &&
      !HasStringAttribute(ax::mojom::StringAttribute::kName)) {
    bool has_only_collection_children = true;
    for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
      if (!static_cast<const BrowserAccessibilityAndroid*>(it.get())
               ->IsCollection()) {
        has_only_collection_children = false;
        break;
      }
    }
    if (has_only_collection_children && InternalChildCount() > 0) {
      return false;
    }
  }

  return true;
}

bool BrowserAccessibilityAndroid::IsFormDescendant() const {
  // Iterate over parents and see if any are a form.
  const BrowserAccessibility* parent = PlatformGetParent();
  while (parent != nullptr) {
    if (ui::IsForm(parent->GetRole())) {
      return true;
    }
    parent = parent->PlatformGetParent();
  }

  return false;
}

bool BrowserAccessibilityAndroid::IsHeading() const {
  return ui::IsHeading(GetRole());
}

bool BrowserAccessibilityAndroid::IsHierarchical() const {
  return (GetRole() == ax::mojom::Role::kTree || IsHierarchicalList());
}

bool BrowserAccessibilityAndroid::IsMultiLine() const {
  return HasState(ax::mojom::State::kMultiline);
}

bool BrowserAccessibilityAndroid::IsMultiselectable() const {
  return HasState(ax::mojom::State::kMultiselectable);
}

bool BrowserAccessibilityAndroid::IsRangeControlWithoutAriaValueText() const {
  return GetData().IsRangeValueSupported() &&
         !HasStringAttribute(ax::mojom::StringAttribute::kAriaValueText) &&
         HasFloatAttribute(ax::mojom::FloatAttribute::kValueForRange);
}

bool BrowserAccessibilityAndroid::IsRequired() const {
  return HasState(ax::mojom::State::kRequired);
}

bool BrowserAccessibilityAndroid::IsScrollable() const {
  return GetBoolAttribute(ax::mojom::BoolAttribute::kScrollable);
}

bool BrowserAccessibilityAndroid::IsSeekControl() const {
  // Range types should have seek control options, except progress bars.
  return GetData().IsRangeValueSupported() &&
         (GetRole() != ax::mojom::Role::kProgressIndicator);
}

bool BrowserAccessibilityAndroid::IsSelected() const {
  return GetBoolAttribute(ax::mojom::BoolAttribute::kSelected);
}

bool BrowserAccessibilityAndroid::IsSlider() const {
  return GetRole() == ax::mojom::Role::kSlider;
}

bool BrowserAccessibilityAndroid::IsSubscript() const {
  return static_cast<ax::mojom::TextPosition>(GetTextPosition()) ==
         ax::mojom::TextPosition::kSubscript;
}

bool BrowserAccessibilityAndroid::IsSuperscript() const {
  return static_cast<ax::mojom::TextPosition>(GetTextPosition()) ==
         ax::mojom::TextPosition::kSuperscript;
}

bool BrowserAccessibilityAndroid::IsTableHeader() const {
  return ui::IsTableHeader(GetRole());
}

bool BrowserAccessibilityAndroid::IsTextSelectable() const {
  return (IsText() || IsAndroidTextView() || IsTextField());
}

bool BrowserAccessibilityAndroid::IsVisibleToUser() const {
  return !IsInvisibleOrIgnored();
}

bool BrowserAccessibilityAndroid::ShouldUsePaneTitle() const {
  // Comboboxes should use paneTitles only when the combobox is expanded.
  return ui::IsComboBox(GetRole()) && IsExpanded();
}

bool BrowserAccessibilityAndroid::IsInterestingOnAndroid() const {
  // The root is not interesting if it doesn't have a title, even
  // though it's focusable.
  if (ui::IsPlatformDocument(GetRole()) && !HasTextContent()) {
    return false;
  }

  // Mark as uninteresting if it's hidden, even if it is focusable.
  if (IsInvisibleOrIgnored()) {
    return false;
  }

  // Walk up the ancestry. A non-focusable child of a control is not
  // interesting. A child of an invisible iframe is also not interesting.
  // A link is never a leaf node so that its children can be navigated
  // when swiping by heading, landmark, etc. So we will also mark the
  // children of a link as not interesting to prevent double utterances.
  const BrowserAccessibility* parent = PlatformGetParent();

  while (parent) {
    // Generally, if a parent is a control (like a combobox) and the child isn't
    // focusable, the child is hidden to reduce clutter.
    // However, an exception is made for options and menu items so they remain
    // exposed for touch interaction.
    if (ui::IsControl(parent->GetRole()) && !IsFocusable() &&
        !IsOptionOrMenuItem(GetRole())) {
      return false;
    }

    if (parent->GetRole() == ax::mojom::Role::kIframe &&
        parent->IsInvisibleOrIgnored()) {
      return false;
    }

    if (parent->GetRole() == ax::mojom::Role::kLink) {
      return false;
    }

    parent = parent->PlatformGetParent();
  }

  // A kMenu container should not be interesting and navigatable.
  if (GetRole() == ax::mojom::Role::kMenu) {
    return false;
  }

  if (features::IsAccessibilityAndroidMathEnabled()) {
    if (GetRole() == ax::mojom::Role::kMathMLMath) {
      return true;
    }

    if (ui::IsMath(GetRole()) && GetRole() != ax::mojom::Role::kMath) {
      return false;
    }
  }

  // Otherwise, focusable nodes are always interesting. Note that IsFocusable()
  // already skips over things like iframes and child frames that are
  // technically focusable but shouldn't be exposed as focusable on Android.
  if (IsFocusable()) {
    // Focusable generic containers with `NameFrom::kNone` and no text of their
    // own are not interesting when they are not leaves, as their descendants
    // will be navigated directly.
    if (GetRole() == ax::mojom::Role::kGenericContainer &&
        GetNameFrom() == ax::mojom::NameFrom::kNone && !HasTextContent() &&
        !IsLeaf()) {
      return false;
    }
    return true;
  }

  // If it's not focusable but has a control role, then it's interesting.
  if (ui::IsControl(GetRole())) {
    return true;
  }

  // Mark progress indicators as interesting, since they are not focusable and
  // not a control, but users should be able to swipe/navigate to them.
  if (GetRole() == ax::mojom::Role::kProgressIndicator) {
    return true;
  }

  // If we are the direct descendant of a link and have no siblings/children,
  // then we are not interesting, return false
  parent = PlatformGetParent();
  if (parent != nullptr && ui::IsLink(parent->GetRole()) &&
      parent->PlatformChildCount() == 1 && PlatformChildCount() == 0) {
    return false;
  }

  // If this node is a label (`Role::kLabelText`), or inside a label, that
  // labels a focusable radio button, mark it as uninteresting because the radio
  // button control will read the label text.
  const BrowserAccessibility* node_to_check = this;
  while (node_to_check && !node_to_check->IsFocusable()) {
    if (node_to_check->GetRole() == ax::mojom::Role::kLabelText) {
      std::set<ui::AXNodeID> labelled_nodes =
          manager()->ax_tree()->GetReverseRelations(
              ax::mojom::IntListAttribute::kLabelledbyIds,
              node_to_check->node()->id());
      for (ui::AXNodeID target_id : labelled_nodes) {
        BrowserAccessibilityAndroid* target =
            static_cast<BrowserAccessibilityAndroid*>(
                manager()->GetFromID(target_id));
        if (target && target->GetRole() == ax::mojom::Role::kRadioButton) {
          return false;
        }
      }
    }
    node_to_check = node_to_check->InternalGetParent();
  }

  // Otherwise, the interesting nodes are leaf nodes with non-whitespace
  // accessible name or text content.

  // First, we determine whether we have a nonempty, nonwhitespace name from
  // attribute or computed contentDescription (such as image annotations).
  bool has_nonwhitespace_name =
      !base::ContainsOnlyChars(
          GetString16Attribute(ax::mojom::StringAttribute::kName),
          base::kWhitespaceUTF16) ||
      !base::ContainsOnlyChars(GetAndroidContentDescription(),
                               base::kWhitespaceUTF16);

  // And, whether we have nonempty, nonwhitespace text.
  bool has_nonwhitespace_text =
      !base::ContainsOnlyChars(GetTextContentUTF16(), base::kWhitespaceUTF16);

  return (IsLeaf() || ui::IsLink(GetRole())) &&
         (has_nonwhitespace_name || has_nonwhitespace_text);
}

BrowserAccessibilityAndroid*
BrowserAccessibilityAndroid::GetHeadingLinkOrLinkHeading() const {
  if (GetRole() != ax::mojom::Role::kHeading) {
    return nullptr;
  }

  // If it has ax::mojom::DefaultActionVerb::kClickAncestor, an element with a
  // click listener is present in its ancestry chain. Heading inside link is an
  // example of this case.
  if (HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb) &&
      (GetData().GetDefaultActionVerb() ==
       ax::mojom::DefaultActionVerb::kClickAncestor)) {
    // Check if it's the case of heading inside link.
    auto* parent =
        static_cast<BrowserAccessibilityAndroid*>(InternalGetParent());
    if (parent && ui::IsLink(parent->GetRole())) {
      return parent;
    }
  }

  // Begin to check if it's the case of link inside heading.
  if (InternalChildCount() != 1) {
    return nullptr;
  }
  auto* child =
      static_cast<BrowserAccessibilityAndroid*>(InternalChildrenBegin().get());
  return ui::IsLink(child->GetRole()) ? child : nullptr;
}

const BrowserAccessibilityAndroid*
BrowserAccessibilityAndroid::GetSoleInterestingNodeFromSubtree() const {
  if (IsInterestingOnAndroid()) {
    return this;
  }

  const BrowserAccessibilityAndroid* sole_interesting_node = nullptr;
  for (const auto& child : PlatformChildren()) {
    const BrowserAccessibilityAndroid* interesting_node =
        static_cast<const BrowserAccessibilityAndroid&>(child)
            .GetSoleInterestingNodeFromSubtree();
    if (interesting_node && sole_interesting_node) {
      // If there are two interesting nodes, return nullptr.
      return nullptr;
    } else if (interesting_node) {
      sole_interesting_node = interesting_node;
    }
  }

  return sole_interesting_node;
}

bool BrowserAccessibilityAndroid::AreInlineTextBoxesLoaded() const {
  if (IsText()) {
    return InternalChildCount() > 0;
  }

  // Return false if any descendant needs to load inline text boxes.
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(it.get());
    if (!child->AreInlineTextBoxesLoaded()) {
      return false;
    }
  }

  // Otherwise return true - either they're all loaded, or there aren't
  // any descendants that need to load inline text boxes.
  return true;
}

int BrowserAccessibilityAndroid::ClickableScore() const {
  // For nodes that do not have the default action verb, return not clickable.
  if (!HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb)) {
    return kNotClickable;
  }

  switch (GetData().GetDefaultActionVerb()) {
    // Differentiate between nodes that are clickable because of an ancestor.
    case ax::mojom::DefaultActionVerb::kClickAncestor:
      return kHasClickAncestor;

    // For all other clickable nodes, check whether the node is also a control
    // on Android, and return score based on the result.
    case ax::mojom::DefaultActionVerb::kActivate:
    case ax::mojom::DefaultActionVerb::kCheck:
    case ax::mojom::DefaultActionVerb::kClick:
    case ax::mojom::DefaultActionVerb::kJump:
    case ax::mojom::DefaultActionVerb::kOpen:
    case ax::mojom::DefaultActionVerb::kPress:
    case ax::mojom::DefaultActionVerb::kSelect:
    case ax::mojom::DefaultActionVerb::kUncheck: {
      return ui::IsControlOnAndroid(GetRole(), IsFocusable())
                 ? kHasClickListenerAndIsControl
                 : kHasClickListener;
    }

    case ax::mojom::DefaultActionVerb::kNone:
    default:
      return kNotClickable;
  }
}

int BrowserAccessibilityAndroid::ExpandedState() const {
  if (IsExpanded() && IsCollapsed()) {
    return ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_PARTIAL;
  } else if (IsExpanded()) {
    return ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_FULL;
  } else if (IsCollapsed()) {
    return ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_COLLAPSED;
  } else {
    return ANDROID_VIEW_ACCESSIBILITY_EXPANDED_STATE_UNDEFINED;
  }
}

bool BrowserAccessibilityAndroid::CanOpenPopup() const {
  return HasIntAttribute(ax::mojom::IntAttribute::kHasPopup);
}

const char* BrowserAccessibilityAndroid::GetClassName() const {
  ax::mojom::Role role = GetRole();

  // TODO(crbug.com/447360631): Once auditing role conversions is completed,
  // consider refactoring this function and `AXRoleToAndroidClassName` for
  // better readability of type conversions.
  if (ui::IsImage(role) && IsClickable()) {
    return ui::kAXImageButtonClassname;
  }

  if (IsTextField()) {
    // On Android, contenteditable needs to be handled the same as any
    // other text field.
    role = ax::mojom::Role::kTextField;
  } else if (IsAndroidTextView()) {
    // On Android, we want to report some extra nodes as TextViews. For example,
    // a <div> that only contains text, or a <p> that only contains text.
    role = ax::mojom::Role::kStaticText;
  }

  // Per HTML-AAM and Core-AAM, a form is only exposed as a landmark when it
  // has an accessible name; unnamed <form> elements remain android.view.View.
  if (role == ax::mojom::Role::kForm &&
      features::IsAccessibilityMapToNewLandmarkClassNamesEnabled() &&
      !GetStringAttribute(ax::mojom::StringAttribute::kName).empty()) {
    return ui::kAXFormClassname;
  }

  return ui::AXRoleToAndroidClassName(role, PlatformGetParent() != nullptr);
}

bool BrowserAccessibilityAndroid::IsAndroidTextView() const {
  return ui::IsAndroidTextViewCandidate(GetRole()) && HasOnlyTextChildren();
}

bool BrowserAccessibilityAndroid::IsChildOfLeaf() const {
  BrowserAccessibility* ancestor = InternalGetParent();

  while (ancestor) {
    if (ancestor->IsLeaf()) {
      return true;
    }
    ancestor = ancestor->InternalGetParent();
  }

  return false;
}

bool BrowserAccessibilityAndroid::IsLeaf() const {
  // Delegate ignored nodes to `BrowserAccessibility::IsLeaf()` (matching
  // `AXNode::IsLeaf()`) without caching in `GetLeafMap()` or querying unignored
  // children in `ComputeIsLeaf()`.
  if (IsIgnored()) {
    return BrowserAccessibility::IsLeaf();
  }

  const auto leaf_it = GetLeafMap().find(this);
  if (leaf_it != GetLeafMap().end()) {
    return leaf_it->second;
  }

  if (BrowserAccessibility::IsLeaf()) {
    // Don't cache result because GetLeafMap() is not cleared if a child
    // crossing the tree boundary is added.
    return true;
  }

  CHECK_GT(node()->GetUnignoredChildCountCrossingTreeBoundary(), 0u);
  bool is_leaf = ComputeIsLeaf();
  GetLeafMap()[this] = is_leaf;
  return is_leaf;
}

bool BrowserAccessibilityAndroid::ComputeIsLeaf() const {
  CHECK(!IsIgnored());

  if (GetData().IsNonAtomicTextField()) {
    // Non-atomic text fields (e.g. contenteditable) should not be leaves when
    // this flag is enabled, allowing their internal structure to be exposed.
    // Atomic text fields like <textarea> remain leaves to maintain existing
    // behavior.
    if (base::FeatureList::IsEnabled(
            features::kAccessibilityExposeNonAtomicTextFieldChildren)) {
      return false;
    }
    return !HasFocusableChild();
  }

  // Document roots (e.g. kRootWebArea and kPdfRoot), and iframes are always
  // allowed to contain children.
  if (ui::IsIframe(GetRole()) || ui::IsPlatformDocument(GetRole())) {
    return false;
  }

  // Button, date, time, and slider controls should not expose their children
  // to Android accessibility APIs.
  switch (GetRole()) {
    case ax::mojom::Role::kButton:
    case ax::mojom::Role::kDate:
    case ax::mojom::Role::kDateTime:
    case ax::mojom::Role::kInputTime:
    case ax::mojom::Role::kSlider:
      return true;
    default:
      break;
  }

  // Links are never leaves.
  if (ui::IsLink(GetRole())) {
    return false;
  }

  // Listboxes with children should never be a leaf node.
  if (GetRole() == ax::mojom::Role::kListBox && InternalChildCount() > 0) {
    return false;
  }

  // For Android only, tab-panels and tab-lists are never leaves. We do this to
  // temporarily get around the gap for aria-labelledby in the Android API.
  // See b/241526393.
  if (GetRole() == ax::mojom::Role::kTabPanel ||
      GetRole() == ax::mojom::Role::kTabList) {
    return false;
  }

  // Focusable nodes with name from attribute should never drop children, unless
  // they only have static text children or generic containers with text.
  if (HasState(ax::mojom::State::kFocusable) &&
      GetNameFrom() == ax::mojom::NameFrom::kAttribute) {
    if ((HasOnlyTextChildren() || HasOnlyTextAndGenericDescendants()) &&
        !HasListMarkerChild()) {
      return true;
    }
    // We exclude options, menu items, and comboboxes to prevent double
    // utterance.
    if (!IsOptionOrMenuItem(GetRole()) &&
        GetRole() != ax::mojom::Role::kComboBoxMenuButton &&
        GetRole() != ax::mojom::Role::kComboBoxSelect) {
      return false;
    }
  }

  // For some nodes, we will consider children before determining if the node
  // is a leaf. For nodes with relevant children, we will return false here
  // and allow the child nodes to be set as a leaf.

  if (GetRole() == ax::mojom::Role::kComboBoxSelect) {
    return true;
  }

  // Nodes with only static text can drop their children, with the exception
  // that list markers have a different role and should not be dropped.
  if (HasOnlyTextChildren() && !HasListMarkerChild()) {
    return true;
  }

  // Headings can drop their children if the name comes from an attribute (e.g.
  // aria-label) in order to avoid announcing the contents twice.
  if (GetRole() == ax::mojom::Role::kHeading &&
      GetNameFrom() == ax::mojom::NameFrom::kAttribute) {
    return IsLeafConsideringChildren();
  }

  // Headings, focusable nodes, and options/menu-items can drop their children
  // if the name comes from the node's contents in order to avoid announcing
  // the contents twice. There are some exceptions where we want nodes to be
  // navigatable despite the screen reader reading the contents twice such as a
  // heading which contains a grid.
  if (HasTextContent() && GetNameFrom() == ax::mojom::NameFrom::kContents &&
      CanDropChildrenWithNameFromContents(*this)) {
    return IsLeafConsideringChildren();
  }
  return false;
}

bool BrowserAccessibilityAndroid::IsLeafConsideringChildren() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!

  // Check for any children that should be exposed and return false if found (by
  // returning false we are saying the parent node is NOT a leaf and this child
  // node should instead be the leaf).
  //
  // If a node has a child that meets any of these criteria, it is NOT a leaf:
  //
  //   * child is focusable
  //   * child is a table, cell, or row
  //
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibility* child = it.get();

    if (child->HasState(ax::mojom::State::kFocusable)) {
      return false;
    }

    if (child->GetRole() == ax::mojom::Role::kTable ||
        child->GetRole() == ax::mojom::Role::kCell ||
        child->GetRole() == ax::mojom::Role::kGridCell ||
        child->GetRole() == ax::mojom::Role::kRow ||
        child->GetRole() == ax::mojom::Role::kLayoutTable ||
        child->GetRole() == ax::mojom::Role::kLayoutTableCell ||
        child->GetRole() == ax::mojom::Role::kLayoutTableRow) {
      return false;
    }

    // Check nested children and return false if any meet above criteria.
    if (!static_cast<BrowserAccessibilityAndroid*>(child)
             ->IsLeafConsideringChildren()) {
      return false;
    }
  }

  // If no such children were found, return true signaling the parent node can
  // be the leaf node.
  return true;
}

bool BrowserAccessibilityAndroid::HasFocusableChild() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibility* child = it.get();
    if (child->HasState(ax::mojom::State::kFocusable)) {
      return true;
    }
    if (static_cast<BrowserAccessibilityAndroid*>(child)->HasFocusableChild()) {
      return true;
    }
  }
  return false;
}

std::u16string BrowserAccessibilityAndroid::GetBrailleLabel() const {
  if (HasStringAttribute(ax::mojom::StringAttribute::kAriaBrailleLabel)) {
    return GetString16Attribute(ax::mojom::StringAttribute::kAriaBrailleLabel);
  }
  return std::u16string();
}

std::u16string BrowserAccessibilityAndroid::GetBrailleRoleDescription() const {
  if (HasStringAttribute(
          ax::mojom::StringAttribute::kAriaBrailleRoleDescription)) {
    return GetString16Attribute(
        ax::mojom::StringAttribute::kAriaBrailleRoleDescription);
  }
  return std::u16string();
}

std::u16string BrowserAccessibilityAndroid::GetTextContentUTF16() const {
  return GetSubstringTextContentUTF16(std::nullopt);
}

bool BrowserAccessibilityAndroid::HasTextContent() const {
  return !GetSubstringTextContentUTF16(/*min_length=*/1).empty();
}

int BrowserAccessibilityAndroid::GetTextContentLengthUTF16() const {
  return GetTextContentUTF16().length();
}

std::u16string BrowserAccessibilityAndroid::GetSubstringTextContentUTF16(
    std::optional<size_t> min_length,
    ui::AXStyleData* style_data) const {
  std::u16string text;
  AppendSubtreeTextRecursive(&text, min_length, style_data);
  return text;
}

void BrowserAccessibilityAndroid::AppendSubtreeTextRecursive(
    std::u16string* accumulated_text,
    std::optional<size_t> min_length,
    ui::AXStyleData* style_data) const {
  CHECK(accumulated_text);
  std::u16string text;
  base::ScopedClosureRunner accumulate_text_and_styling(base::BindOnce(
      [](const BrowserAccessibilityAndroid& node, std::u16string* dest,
         std::u16string& src, ui::AXStyleData* style_data) {
        PopulateStyleData(node, *dest, src, style_data);
        base::StrAppend(dest, {std::move(src)});
      },
      std::cref(*this), base::Unretained(accumulated_text), std::ref(text),
      base::Unretained(style_data)));

  if (ui::IsIframe(GetRole())) {
    return;
  }

  // First, always return the `value` attribute if this is an input field.
  std::u16string value = GetValueForControl();
  const bool is_non_atomic_text_field = IsNonAtomicTextField();
  if (ShouldPromoteValueToTextProperty(value) && !is_non_atomic_text_field) {
    text = std::move(value);
    return;
  }

  // For color wells, the color is stored in separate attributes.
  // Perhaps we could return color names in the future?
  if (GetRole() == ax::mojom::Role::kColorWell) {
    unsigned int color = static_cast<unsigned int>(
        GetIntAttribute(ax::mojom::IntAttribute::kColorValue));
    text = base::UTF8ToUTF16(skia::SkColorToHexString(color));
    return;
  }

  AndroidNameTo name_to = ComputeAndroidNameTo();
  if (name_to == AndroidNameTo::kText && !is_non_atomic_text_field) {
    // Skip this mapping for a range control with aria-valuetext. The value is
    // not visually rendered, and should be mapped to state description instead.
    if (GetData().IsRangeValueSupported() &&
        HasStringAttribute(ax::mojom::StringAttribute::kAriaValueText)) {
      return;
    }
    text = GetNameAsString16();
  }

  // For almost all focusable nodes we try to get text from contents, but for
  // the root node that's redundant and often way too verbose.
  if (ui::IsPlatformDocument(GetRole())) {
    return;
  }

  // A role="separator" is a leaf, and cannot get name from contents, even if
  // author appends text children.
  if (GetRole() == ax::mojom::Role::kSplitter) {
    return;
  }

  // Compute whether this node's name attribute should override its text. This
  // is used in the below block to determine whether we should proceed with
  // surfacing text at all. Name overrides text when we've mapped name to
  // Android's content description, it is non-empty, and this node's role
  // supports name overriding child text contents.
  bool name_overrides_text =
      ui::SupportsNamingWithChildContent(GetRole()) &&
      name_to == AndroidNameTo::kContentDescription &&
      !GetStringAttribute(ax::mojom::StringAttribute::kName).empty();

  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  // Only for roles that do not support naming with child content, we loop
  // through the children, in order to populate the visual content (use Android
  // text API), in addition to populating the aria label information.
  if (text.empty() && !name_overrides_text &&
      ((HasOnlyTextChildren() && !HasListMarkerChild()) ||
       (IsFocusable() && HasOnlyTextAndImageChildren()))) {
    for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
      static_cast<BrowserAccessibilityAndroid*>(it.get())
          ->AppendSubtreeTextRecursive(&text, min_length, style_data);
      if (min_length && text.size() >= *min_length) {
        break;
      }
    }
  }

  if (is_non_atomic_text_field && text.empty()) {
    text = std::move(value);
  }

  // Append the URL/filename only if we don't already have an accessible name.
  if (text.empty() &&
      (ui::IsLink(GetRole()) || ui::IsImageOrVideo(GetRole())) &&
      !HasExplicitlyEmptyName() &&
      ComputeAndroidNameTo() == AndroidNameTo::kText) {
    std::u16string url = GetString16Attribute(ax::mojom::StringAttribute::kUrl);
    text = ui::AXUrlBaseText(url);
  }
}

void BrowserAccessibilityAndroid::AppendSubtreeMathMlTextRecursive(
    std::vector<std::u16string>& accumulated_text_parts) const {
  if (!ui::IsMath(GetRole()) && !ui::IsText(GetRole())) {
    return;
  }

  if (ComputeAndroidNameTo() == AndroidNameTo::kText) {
    std::u16string text = GetNameAsString16();
    if (!text.empty()) {
      accumulated_text_parts.push_back(std::move(text));
      return;
    }
  }

  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    static_cast<BrowserAccessibilityAndroid*>(it.get())
        ->AppendSubtreeMathMlTextRecursive(accumulated_text_parts);
  }
}

BrowserAccessibilityAndroid::EarlyExitPredicate
BrowserAccessibilityAndroid::NonEmptyPredicate() {
  return base::BindRepeating(
      [](const std::u16string& partial) { return partial.size() > 0; });
}

BrowserAccessibilityAndroid::EarlyExitPredicate
BrowserAccessibilityAndroid::LengthAtLeast(size_t length) {
  return base::BindRepeating(
      [](size_t length, const std::u16string& partial) {
        return partial.length() > length;
      },
      length);
}

std::u16string BrowserAccessibilityAndroid::GetValueForControl() const {
  std::u16string value = BrowserAccessibility::GetValueForControl();

  // Optionally replace entered password text with bullet characters
  // based on a user preference.
  if (IsPasswordField()) {
    if (ui::AccessibilityState::ShouldRespectDisplayedPasswordText()) {
      // In the Chrome accessibility tree, the value of a password node is
      // unobscured. However, if ShouldRespectDisplayedPasswordText() returns
      // true we should try to expose whatever's actually visually displayed,
      // whether that's the actual password or dots or whatever. To do this
      // we rely on the password field's shadow dom.
      value = BrowserAccessibility::GetTextContentUTF16();
    } else if (!ui::AccessibilityState::ShouldExposePasswordText()) {
      value = std::u16string(value.size(), ui::kSecurePasswordBullet);
    }
  }

  return value;
}

std::u16string BrowserAccessibilityAndroid::GetAccessibleNameForTarget(
    AndroidNameTo target) const {
  if (ComputeAndroidNameTo() == target) {
    return GetNameAsString16();
  }
  return u"";
}

std::u16string BrowserAccessibilityAndroid::GetAndroidText() const {
  return GetTextContentUTF16();
}

std::u16string BrowserAccessibilityAndroid::GetAndroidHint() const {
  std::vector<std::u16string> strings;

  // TODO(accessibility): Remove this path once we roll out supplemental
  // descriptions.
  if (!ShouldPopulateSupplementalDescriptionApi()) {
    // If we're returning the value as the main text, the name needs to be
    // part of the hint.
    if (ShouldPromoteValueToTextProperty(GetValueForControl()) &&
        ComputeAndroidNameTo() == AndroidNameTo::kText) {
      if (std::u16string name = GetNameAsString16(); !name.empty()) {
        strings.push_back(name);
      }
    }
  }

  if (GetData().GetNameFrom() != ax::mojom::NameFrom::kPlaceholder) {
    std::u16string placeholder =
        GetString16Attribute(ax::mojom::StringAttribute::kPlaceholder);
    if (!placeholder.empty()) {
      strings.push_back(placeholder);
    }
  }

  std::u16string description =
      GetString16Attribute(ax::mojom::StringAttribute::kDescription);
  // If the description is the same as tooltip text and is already mapped to
  // Android tooltip text API, do not map it to Android hint.
  if (!description.empty() && description != GetAndroidTooltipText()) {
    strings.push_back(description);
  }

  return base::JoinString(strings, u" ");
}

std::u16string BrowserAccessibilityAndroid::GetAndroidTooltipText() const {
  return GetString16Attribute(ax::mojom::StringAttribute::kTooltip);
}

std::u16string BrowserAccessibilityAndroid::GetAndroidPaneTitle() const {
  if (ui::IsComboBox(GetRole()) && IsExpanded()) {
    return GetComboboxExpandedText();
  } else {
    NOTREACHED();
  }
}

std::u16string BrowserAccessibilityAndroid::GetAndroidStateDescription() const {
  std::vector<std::u16string> state_descs;

  // For multiselectable state, generate a state description. We do not set a
  // state description for pop up/<select> to prevent double utterances.
  // TODO(crbug.com/40864556): Consider whether other combobox roles should be
  // accounted for.
  if (IsMultiselectable() && GetRole() != ax::mojom::Role::kPopUpButton &&
      GetRole() != ax::mojom::Role::kComboBoxSelect) {
    state_descs.push_back(GetMultiselectableStateDescription());
  }

  // For switches, determine the current switch state and append the
  // corresponding "On" or "Off" to the state description.
  // TODO(crbug.com/536089300): Consider removing this state description once
  // all web-based switch controls have equal announcement on Android.
  if (GetRole() == ax::mojom::Role::kSwitch) {
    state_descs.push_back(GetSwitchStateDescription());
  }

  // For radio buttons, we will communicate how many radio buttons are in the
  // group and which one is selected/checked (e.g. "in group, option x of y")
  if (GetRole() == ax::mojom::Role::kRadioButton) {
    state_descs.push_back(GetRadioButtonStateDescription());
  }

  // For nodes with non-trivial aria-current values, communicate state.
  if (HasAriaCurrent()) {
    state_descs.push_back(GetAriaCurrentStateDescription());
  }

  // For range controls, retrieve the aria-valuetext.
  if (GetData().IsRangeValueSupported()) {
    std::u16string value_text;
    // Fall back to aria-valuenow for non editable spinbuttons.
    if (GetRole() == ax::mojom::Role::kSpinButton && !IsTextField()) {
      value_text = GetValueForControl();
    } else {
      value_text =
          GetString16Attribute(ax::mojom::StringAttribute::kAriaValueText);
    }
    if (value_text.empty() &&
        GetRole() == ax::mojom::Role::kProgressIndicator &&
        !HasFloatAttribute(ax::mojom::FloatAttribute::kValueForRange)) {
      state_descs.push_back(GetLocalizedString(IDS_AX_INDETERMINATE_VALUE));
    }
    if (!value_text.empty()) {
      state_descs.push_back(value_text);
    }
  }

  // Concatenate all state descriptions and return.
  return base::JoinString(state_descs, u" ");
}

std::u16string BrowserAccessibilityAndroid::GetAndroidContainerTitle() const {
  return GetAccessibleNameForTarget(AndroidNameTo::kContainerTitle);
}

std::u16string BrowserAccessibilityAndroid::GetAndroidContentDescription()
    const {
  AndroidNameTo name_to = ComputeAndroidNameTo();
  if (name_to != AndroidNameTo::kContentDescription) {
    if (features::IsAccessibilityAndroidMathEnabled() &&
        GetRole() == ax::mojom::Role::kMathMLMath) {
      // Some screen readers ignore {@link AccessibilityNodeInfo#getText()} if a
      // content description is provided.
      if (name_to == AndroidNameTo::kText && HasTextContent()) {
        return u"";
      }

      // The AccessibilityAndroidMath feature makes the MathML root interesting
      // and other MathML nodes uninteresting. Add a content description in case
      // the screen reader does not support "Math content" granularity.
      std::vector<std::u16string> text_parts;
      AppendSubtreeMathMlTextRecursive(text_parts);

      // Use a space to join parts to prevent <msup><mn>2</mn><mn>2</mn></msup>
      // from being read as 22.
      return base::JoinString(text_parts, u" ");
    }

    return u"";
  }

  std::u16string name = GetNameAsString16();

  // If we have explicit alt text (author intent), return it.
  if (!name.empty()) {
    return name;
  }

  // A canvas annotation serves as the primary label for the canvas element
  // if no developer-specified name (author intent) is present.
  if (GetRole() == ax::mojom::Role::kCanvas) {
    return GetCanvasAnnotationText();
  }

  if (ui::IsImage(GetRole())) {
    return GetImageAnnotationText();
  }

  return u"";
}

std::u16string BrowserAccessibilityAndroid::GetAndroidSupplementalDescription()
    const {
  if (ComputeAndroidNameTo() == AndroidNameTo::kSupplementalDescription) {
    return GetNameAsString16();
  }

  // The control's value has been promoted to the primary `text` field.
  // In this situation, the accessible name (which was originally destined
  // for `text`) should be demoted to `supplementalDescription`.
  if (ShouldPopulateSupplementalDescriptionApi() &&
      ShouldPromoteValueToTextProperty(GetValueForControl()) &&
      ComputeAndroidNameTo() == AndroidNameTo::kText) {
    return GetNameAsString16();
  }

  // We only return the annotation here if the node has a name.
  // If GetNameAsString16() is empty, the annotation was already used
  // as the name in GetAndroidContentDescription(), so we don't want it here as
  // well.
  if (!GetNameAsString16().empty()) {
    // If the canvas already has a developer name, expose the annotation
    // as supplemental description.
    if (GetRole() == ax::mojom::Role::kCanvas) {
      return GetCanvasAnnotationText();
    }
    if (ui::IsImage(GetRole())) {
      return GetImageAnnotationText();
    }
  }

  return u"";
}

std::u16string BrowserAccessibilityAndroid::GetMultiselectableStateDescription()
    const {
  // Count the number of selectable children and selected children.
  int child_count = 0;
  int selected_count = 0;
  for (const auto& child : PlatformChildren()) {
    const BrowserAccessibilityAndroid& android_child =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    if (ui::IsSelectSupported(android_child.GetRole())) {
      child_count++;
    }
    if (android_child.IsSelected()) {
      selected_count++;
    }
  }

  // Prefer the set size when available, since it properly accounts for
  // ordered sets and aria-setsize. Roles that do not compute a set size
  // (e.g. role="grid") fall back to the count computed above.
  if (std::optional<int> set_size = GetSetSize()) {
    child_count = *set_size;
  }

  // If none are selected, return special case.
  if (!selected_count) {
    return GetLocalizedString(IDS_AX_MULTISELECTABLE_STATE_DESCRIPTION_NONE);
  }

  // Generate a state description of the form: "multiselectable, x of y
  // selected.".
  std::vector<std::u16string> values;
  values.push_back(base::NumberToString16(selected_count));
  values.push_back(base::NumberToString16(child_count));
  return base::ReplaceStringPlaceholders(
      GetLocalizedString(IDS_AX_MULTISELECTABLE_STATE_DESCRIPTION), values,
      nullptr);
}

std::u16string BrowserAccessibilityAndroid::GetSwitchStateDescription() const {
  // Due to API limitations, switches currently use the checked property to
  // signal their state. If a switch is marked as "checked", we return "On",
  // otherwise we return "Off".
  if (IsChecked()) {
    return GetLocalizedString(IDS_AX_TOGGLE_BUTTON_ON);
  }
  return GetLocalizedString(IDS_AX_TOGGLE_BUTTON_OFF);
}

std::u16string BrowserAccessibilityAndroid::GetAriaCurrentStateDescription()
    const {
  int message_id;
  switch (static_cast<ax::mojom::AriaCurrentState>(
      GetIntAttribute(ax::mojom::IntAttribute::kAriaCurrentState))) {
    case ax::mojom::AriaCurrentState::kPage:
      message_id = IDS_AX_ARIA_CURRENT_PAGE;
      break;
    case ax::mojom::AriaCurrentState::kStep:
      message_id = IDS_AX_ARIA_CURRENT_STEP;
      break;
    case ax::mojom::AriaCurrentState::kLocation:
      message_id = IDS_AX_ARIA_CURRENT_LOCATION;
      break;
    case ax::mojom::AriaCurrentState::kDate:
      message_id = IDS_AX_ARIA_CURRENT_DATE;
      break;
    case ax::mojom::AriaCurrentState::kTime:
      message_id = IDS_AX_ARIA_CURRENT_TIME;
      break;
    case ax::mojom::AriaCurrentState::kTrue:
    default:
      message_id = IDS_AX_ARIA_CURRENT_TRUE;
      break;
  }

  return GetLocalizedString(message_id);
}

std::u16string BrowserAccessibilityAndroid::GetRadioButtonStateDescription()
    const {
  // The radio button should have an IntListAttribute of kRadioGroupIds, with
  // a length of the total number of radio buttons in this group. Blink sets
  // these attributes for all nodes automatically, including for nodes of
  // <input type="radio"> which share a common name. If the list is empty,
  // escape with empty string.
  base::span<const ui::AXNodeID> group_ids =
      GetIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds);

  if (group_ids.empty() || group_ids.size() == 1) {
    return std::u16string();
  }

  // Adding a stateDescription will override the 'checked' utterance in some
  // downstream services like TalkBack, so add it to state as well.
  int message_id = IsChecked()
                       ? IDS_AX_RADIO_BUTTON_STATE_DESCRIPTION_CHECKED
                       : IDS_AX_RADIO_BUTTON_STATE_DESCRIPTION_UNCHECKED;

  return base::ReplaceStringPlaceholders(
      GetLocalizedString(message_id),
      std::vector<std::u16string>(
          {base::NumberToString16(GetItemIndex().value_or(0) + 1),
           base::NumberToString16(group_ids.size())}),
      /* offsets */ nullptr);
}

std::u16string BrowserAccessibilityAndroid::GetComboboxExpandedText() const {
  // We consider three common ARIA combobox patterns (see [1]):
  //
  // 1. ARIA 1.1 wrapper pattern:
  //    <div role="combobox">
  //      <input type="text" aria-controls="options">
  //      <ul role="listbox" id="options">...</ul>
  //    </div>
  //
  // 2. ARIA 1.0 input combobox pattern:
  //    <input type="text" role="combobox" aria-owns="options">
  //    <ul role="listbox" id="options">...</ul>
  //
  // 3. ARIA 1.2+ select-only / button combobox pattern:
  //    <div role="combobox" aria-expanded="true"
  //         aria-controls="options">...</div>
  //    <ul role="listbox" id="options">...</ul> (Can be in a detached portal)
  //
  // [1] https://www.w3.org/WAI/ARIA/apg/patterns/combobox/

  // First, look for a child input element holding aria-controls (ARIA 1.1):
  const BrowserAccessibilityAndroid* controlling_node = nullptr;
  for (const auto& child : PlatformChildren()) {
    const BrowserAccessibilityAndroid& android_child =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    if (android_child.IsTextField()) {
      controlling_node = &android_child;
      break;
    }
  }

  // If there is no child text field, check if `this` is the input (ARIA 1.0)
  // or a select-only combobox directly controlling options (ARIA 1.2+).
  if (!controlling_node) {
    controlling_node = this;
  }

  // Get the aria-controls nodes of `controlling_node`.
  std::vector<BrowserAccessibility*> controls =
      manager()->GetAriaControls(controlling_node);

  // We look for a single container element which holds the combobox options. If
  // the combobox uses `aria-owns` instead (such as ARIA 1.0), or does not have
  // a single `aria-controls` target, try fallbacks to inspect owned/child
  // collections.
  if (controls.size() != 1) {
    return GetComboboxExpandedTextFallback();
  }

  // `controlled_node` needs to be a combobox container, if not, try fallbacks.
  BrowserAccessibilityAndroid* controlled_node =
      static_cast<BrowserAccessibilityAndroid*>(controls[0]);
  if (!ui::IsComboBoxContainer(controlled_node->GetRole())) {
    return GetComboboxExpandedTextFallback();
  }

  // For dialogs, return special case string.
  if (controlled_node->GetRole() == ax::mojom::Role::kDialog) {
    return GetLocalizedString(IDS_AX_COMBOBOX_EXPANDED_DIALOG);
  }

  // Find `controlled_node` set size, or return default string.
  if (!controlled_node->GetSetSize()) {
    return GetLocalizedString(IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_DEFAULT);
  }

  // Replace placeholder with count and return string.
  return base::ReplaceStringPlaceholders(
      GetLocalizedString(
          IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_X_OPTIONS_AVAILABLE),
      base::NumberToString16(*controlled_node->GetSetSize()), nullptr);
}

std::u16string BrowserAccessibilityAndroid::GetComboboxExpandedTextFallback()
    const {
  // If a combobox was of an indeterminate form, attempt any special cases here,
  // or return "expanded" as a final option.

  // Check for child nodes that are collections.
  int child_collection_count = 0;
  const BrowserAccessibilityAndroid* collection_node = nullptr;
  for (const auto& child : PlatformChildren()) {
    const auto& android_child =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    if (android_child.IsCollection()) {
      child_collection_count++;
      collection_node = &android_child;
    }
  }

  // If we find none, or more than one, we will not be able to determine the
  // correct utterance, so return a default string instead.
  if (child_collection_count != 1) {
    return GetLocalizedString(IDS_AX_COMBOBOX_EXPANDED);
  }

  // Find |collection_node| set size, or return defaul string.
  if (!collection_node->GetSetSize()) {
    return GetLocalizedString(IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_DEFAULT);
  }

  // Replace placeholder with count and return string.
  return base::ReplaceStringPlaceholders(
      GetLocalizedString(
          IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_X_OPTIONS_AVAILABLE),
      base::NumberToString16(*collection_node->GetSetSize()), nullptr);
}

std::string BrowserAccessibilityAndroid::GetRoleString() const {
  return ui::ToString(GetRole());
}

int BrowserAccessibilityAndroid::GetChecked() const {
  ax::mojom::CheckedState checkedState = GetData().GetCheckedState();
  switch (checkedState) {
    case ax::mojom::CheckedState::kNone:
    case ax::mojom::CheckedState::kFalse:
      return ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_FALSE;
    case ax::mojom::CheckedState::kTrue:
      return ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_TRUE;
    case ax::mojom::CheckedState::kMixed:
      return ANDROID_VIEW_ACCESSIBILITY_CHECKED_STATE_PARTIAL;
  }
}

std::u16string BrowserAccessibilityAndroid::GetAndroidRoleDescription() const {
  // If an element has an aria-roledescription set, use that value by default.
  if (HasStringAttribute(ax::mojom::StringAttribute::kRoleDescription)) {
    return GetString16Attribute(ax::mojom::StringAttribute::kRoleDescription);
  }

  // As a special case, if we have a heading level return a string like
  // "heading level 1", etc. - and if the heading consists of a link,
  // append the word link as well.
  if (GetRole() == ax::mojom::Role::kHeading) {
    std::vector<std::u16string> role_description;
    int level = GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel);
    if (level >= 1 && level <= 6) {
      std::vector<std::u16string> values;
      values.push_back(base::NumberToString16(level));
      role_description.push_back(base::ReplaceStringPlaceholders(
          GetLocalizedString(IDS_AX_ROLE_HEADING_WITH_LEVEL), values, nullptr));
    } else {
      role_description.push_back(GetLocalizedString(IDS_AX_ROLE_HEADING));
    }

    if (GetHeadingLinkOrLinkHeading() != nullptr) {
      role_description.push_back(GetLocalizedString(IDS_AX_ROLE_LINK));
    }

    // For visited links, we additionally want to append "visited" to the
    // description.
    if (HasState(ax::mojom::State::kVisited)) {
      role_description.push_back(GetLocalizedString(IDS_AX_STATE_LINK_VISITED));
    }

    return base::JoinString(role_description, u" ");
  }

  // If this node is a link and the parent is a heading, return the role
  // description of the parent (e.g. "heading 1 link").
  if (ui::IsLink(GetRole()) && PlatformGetParent()) {
    BrowserAccessibilityAndroid* parent =
        static_cast<BrowserAccessibilityAndroid*>(PlatformGetParent());
    if (parent && parent->GetHeadingLinkOrLinkHeading() != nullptr) {
      return parent->GetAndroidRoleDescription();
    }
  }

  // If this node is a link and visited, append "visited" to the description.
  if (ui::IsLink(GetRole())) {
    std::vector<std::u16string> role_description = {
        GetLocalizedStringForRoleDescription()};
    if (HasState(ax::mojom::State::kVisited)) {
      role_description.push_back(GetLocalizedString(IDS_AX_STATE_LINK_VISITED));
    }
    return base::JoinString(role_description, u" ");
  }

  // If this node is an image, check status and potentially add unlabeled role.
  auto* manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(this->manager());
  if (manager->ShouldAllowImageDescriptions()) {
    if (ShouldInformUserAboutUnlabeledImage(
            GetData().GetImageAnnotationStatus())) {
      return GetLocalizedRoleDescriptionForUnlabeledImage();
    }
  }

  // For buttons with a kHasPopup attribute, return a more specific role.
  if (ui::IsButton(GetRole())) {
    if (auto popup_description =
            GetPopupRoleDescription(static_cast<ax::mojom::HasPopup>(
                GetIntAttribute(ax::mojom::IntAttribute::kHasPopup)))) {
      return *popup_description;
    }
  }

  switch (GetRole()) {
    case ax::mojom::Role::kAlertDialog:
    case ax::mojom::Role::kAudio:
    case ax::mojom::Role::kButton:
    case ax::mojom::Role::kCheckBox:
    case ax::mojom::Role::kCode:
    case ax::mojom::Role::kColumnHeader:
    case ax::mojom::Role::kDescriptionList:
    case ax::mojom::Role::kDialog:
    case ax::mojom::Role::kDetails:
    case ax::mojom::Role::kEmphasis:
    case ax::mojom::Role::kForm:
    case ax::mojom::Role::kGrid:
    case ax::mojom::Role::kImage:
    case ax::mojom::Role::kListBox:
    case ax::mojom::Role::kProgressIndicator:
    case ax::mojom::Role::kRadioButton:
    case ax::mojom::Role::kRowGroup:
    case ax::mojom::Role::kRowHeader:
    case ax::mojom::Role::kSectionFooter:
    case ax::mojom::Role::kSectionHeader:
    case ax::mojom::Role::kSectionWithoutName:
    case ax::mojom::Role::kSlider:
    case ax::mojom::Role::kStrong:
    case ax::mojom::Role::kSubscript:
    case ax::mojom::Role::kSuperscript:
    case ax::mojom::Role::kSvgRoot:
    case ax::mojom::Role::kSwitch:
    case ax::mojom::Role::kTable:
    case ax::mojom::Role::kTextField:
    case ax::mojom::Role::kTime:
    case ax::mojom::Role::kToggleButton:
    case ax::mojom::Role::kTreeGrid:
      // No role description on Android.
      break;

    // Roles not used on Android.
    case ax::mojom::Role::kCaret:
    case ax::mojom::Role::kColumn:
    case ax::mojom::Role::kListGrid:
    case ax::mojom::Role::kMenuItemSeparator:
    case ax::mojom::Role::kPdfActionableHighlight:
    case ax::mojom::Role::kPdfRoot:
    case ax::mojom::Role::kTableHeaderContainer:
    case ax::mojom::Role::kWebView: {
      ax::mojom::Role role = GetRole();
      base::debug::Alias(&role);
      NOTREACHED() << "Role: " << static_cast<int>(role);
    }

    case ax::mojom::Role::kCaption:
      // Default is empty.
      return GetLocalizedString(IDS_AX_ROLE_CAPTION);
    case ax::mojom::Role::kFigure:
      // Default is IDS_AX_ROLE_FIGURE.
      return GetLocalizedString(IDS_AX_ROLE_GRAPHIC);
    case ax::mojom::Role::kHeader:
      // Default is IDS_AX_ROLE_HEADER. Keep roleDescription populated when
      // new landmark classNames are enabled until the deprecation flag is
      // also enabled.
      return features::ShouldDeprecateLandmarkRoleDescriptions()
                 ? std::u16string()
                 : GetLocalizedString(IDS_AX_ROLE_BANNER);
    case ax::mojom::Role::kMenuItemCheckBox:
      // Default is no special role description.
      return GetLocalizedString(IDS_AX_ROLE_CHECK_BOX);
    case ax::mojom::Role::kMenuItemRadio:
      // Default is no special role description.
      return GetLocalizedString(IDS_AX_ROLE_RADIO);
    case ax::mojom::Role::kVideo:
      // Default is no special role description.
      return GetLocalizedString(IDS_AX_MEDIA_VIDEO_ELEMENT);

    case ax::mojom::Role::kComment:
    case ax::mojom::Role::kContentDeletion:
    case ax::mojom::Role::kContentInsertion:
    case ax::mojom::Role::kMark:
    case ax::mojom::Role::kSuggestion:
      return features::
                     IsAccessibilityDeprecateEditorialAnnotationsRoleDescriptionsEnabled()
                 ? std::u16string()
                 : GetLocalizedStringForRoleDescription();

    // Landmark roles with Android className mappings (including navigation and
    // search, whose classNames are already enabled unconditionally) keep
    // roleDescription populated until the paired deprecation flag is enabled
    // alongside the className flag.
    case ax::mojom::Role::kBanner:
    case ax::mojom::Role::kComplementary:
    case ax::mojom::Role::kContentInfo:
    case ax::mojom::Role::kFooter:
    case ax::mojom::Role::kMain:
    case ax::mojom::Role::kNavigation:
    case ax::mojom::Role::kRegion:
    case ax::mojom::Role::kSearch:
      return features::ShouldDeprecateLandmarkRoleDescriptions()
                 ? std::u16string()
                 : GetLocalizedStringForRoleDescription();

    // Document structure roles with new Android className mappings keep
    // roleDescription populated until the paired deprecation flag is enabled
    // alongside the className flag.
    case ax::mojom::Role::kNote:
    case ax::mojom::Role::kTerm:
      return features::ShouldDeprecateDocumentStructureRoleDescriptions()
                 ? std::u16string()
                 : GetLocalizedStringForRoleDescription();

    // Text formatting roles with new Android className mappings keep
    // roleDescription populated until the paired deprecation flag is enabled
    // alongside the className flag.
    case ax::mojom::Role::kBlockquote:
      return features::ShouldDeprecateTextFormattingRoleDescriptions()
                 ? std::u16string()
                 : GetLocalizedStringForRoleDescription();
    default:
      return GetLocalizedStringForRoleDescription();
  }

  return std::u16string();
}

std::string BrowserAccessibilityAndroid::GetCSSDisplay() const {
  std::string display =
      node()->GetStringAttribute(ax::mojom::StringAttribute::kDisplay);

  // Since this method is used to determine whether a text node is inline or
  // block, we can filter out other values like list-item or table-cell
  if (display == "inline" || display == "block" || display == "inline-block") {
    return display;
  }
  return std::string();
}

float BrowserAccessibilityAndroid::GetTextSize() const {
  return GetFloatAttribute(ax::mojom::FloatAttribute::kFontSize);
}

int BrowserAccessibilityAndroid::GetTextStyle() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kTextStyle);
}

int BrowserAccessibilityAndroid::GetTextPosition() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kTextPosition);
}

int BrowserAccessibilityAndroid::GetTextColor() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kColor);
}

int BrowserAccessibilityAndroid::GetTextBackgroundColor() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kBackgroundColor);
}

std::string BrowserAccessibilityAndroid::GetFontFamily() const {
  return GetStringAttribute(ax::mojom::StringAttribute::kFontFamily);
}

std::optional<int> BrowserAccessibilityAndroid::GetItemIndex() const {
  std::optional<int> index;
  if (IsRangeControlWithoutAriaValueText()) {
    // Return a percentage here for live feedback in an AccessibilityEvent.
    // The exact value is returned in RangeCurrentValue. Exclude sliders with
    // an aria-valuetext set, as a percentage is not meaningful in those cases.
    float min = GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange);
    float max = GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange);
    float value = GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange);
    if (max > min && value >= min && value <= max) {
      index = static_cast<int>(((value - min)) * 100 / (max - min));
    }
  } else {
    std::optional<int> pos_in_set = GetPosInSet();
    if (pos_in_set && *pos_in_set > 0) {
      index = *pos_in_set - 1;
    }
  }
  return index;
}

std::optional<int> BrowserAccessibilityAndroid::GetItemCount() const {
  std::optional<int> count;
  if (IsRangeControlWithoutAriaValueText()) {
    // An AccessibilityEvent can only return integer information about a
    // seek control, so we return a percentage. The real range is returned
    // in RangeMin and RangeMax. Exclude sliders with an aria-valuetext set,
    // as a percentage is not meaningful in those cases.
    count = 100;
  } else {
    if (IsCollection() && GetSetSize()) {
      count = *GetSetSize();
    }
  }
  return count;
}

int BrowserAccessibilityAndroid::GetSelectedItemCount() const {
  // Count the number of selected children.
  int selected_count = 0;
  for (const auto& child : PlatformChildren()) {
    const BrowserAccessibilityAndroid& android_child =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    if (android_child.IsSelected()) {
      selected_count++;
    }
  }

  return selected_count;
}

int BrowserAccessibilityAndroid::GetSelectionMode() const {
  if (IsMultiselectable()) {
    return ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_MULTIPLE;
  } else if (HasSelectActionVerbChildren()) {
    return ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_SINGLE;
  } else {
    return ANDROID_VIEW_ACCESSIBILITY_SELECTION_MODE_NONE;
  }
}

bool BrowserAccessibilityAndroid::HasSelectActionVerb() const {
  return HasIntAttribute(ax::mojom::IntAttribute::kDefaultActionVerb) &&
         (GetData().GetDefaultActionVerb() ==
          ax::mojom::DefaultActionVerb::kSelect);
}

bool BrowserAccessibilityAndroid::HasSelectActionVerbChildren() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(it.get());
    if (child->HasSelectActionVerb()) {
      return true;
    }
  }
  return false;
}

bool BrowserAccessibilityAndroid::CanScrollForward() const {
  if (IsSlider()) {
    float value = GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange);
    float max = GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange);
    return value < max;
  } else {
    return CanScrollRight() || CanScrollDown();
  }
}

bool BrowserAccessibilityAndroid::CanScrollBackward() const {
  if (IsSlider()) {
    float value = GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange);
    float min = GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange);
    return value > min;
  } else {
    return CanScrollLeft() || CanScrollUp();
  }
}

bool BrowserAccessibilityAndroid::CanScrollUp() const {
  return GetScrollY() > GetMinScrollY() && IsScrollable();
}

bool BrowserAccessibilityAndroid::CanScrollDown() const {
  return GetScrollY() < GetMaxScrollY() && IsScrollable();
}

bool BrowserAccessibilityAndroid::CanScrollLeft() const {
  return GetScrollX() > GetMinScrollX() && IsScrollable();
}

bool BrowserAccessibilityAndroid::CanScrollRight() const {
  return GetScrollX() < GetMaxScrollX() && IsScrollable();
}

int BrowserAccessibilityAndroid::GetScrollX() const {
  int value = 0;
  GetIntAttribute(ax::mojom::IntAttribute::kScrollX, &value);
  return value;
}

int BrowserAccessibilityAndroid::GetScrollY() const {
  int value = 0;
  GetIntAttribute(ax::mojom::IntAttribute::kScrollY, &value);
  return value;
}

int BrowserAccessibilityAndroid::GetMinScrollX() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kScrollXMin);
}

int BrowserAccessibilityAndroid::GetMinScrollY() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kScrollYMin);
}

int BrowserAccessibilityAndroid::GetMaxScrollX() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kScrollXMax);
}

int BrowserAccessibilityAndroid::GetMaxScrollY() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kScrollYMax);
}

bool BrowserAccessibilityAndroid::Scroll(int direction,
                                         bool is_page_scroll) const {
  int x_initial = GetIntAttribute(ax::mojom::IntAttribute::kScrollX);
  int x_min = GetIntAttribute(ax::mojom::IntAttribute::kScrollXMin);
  int x_max = GetIntAttribute(ax::mojom::IntAttribute::kScrollXMax);
  int y_initial = GetIntAttribute(ax::mojom::IntAttribute::kScrollY);
  int y_min = GetIntAttribute(ax::mojom::IntAttribute::kScrollYMin);
  int y_max = GetIntAttribute(ax::mojom::IntAttribute::kScrollYMax);

  // Figure out the bounding box of the visible portion of this scrollable
  // view so we know how much to scroll by.
  gfx::Rect bounds;
  if (ui::IsPlatformDocument(GetRole()) && !PlatformGetParent()) {
    // If this is the root node, use the bounds of the view to determine how big
    // one page is.
    if (!manager()->delegate()) {
      return false;
    }
    bounds = manager()->delegate()->AccessibilityGetViewBounds();
  } else if (ui::IsPlatformDocument(GetRole()) && PlatformGetParent()) {
    // If this is a web area inside of an iframe, try to use the bounds of
    // the containing element.
    BrowserAccessibility* parent = PlatformGetParent();
    while (parent && (parent->GetClippedRootFrameBoundsRect().width() == 0 ||
                      parent->GetClippedRootFrameBoundsRect().height() == 0)) {
      parent = parent->PlatformGetParent();
    }
    if (parent) {
      bounds = parent->GetClippedRootFrameBoundsRect();
    } else {
      bounds = GetClippedRootFrameBoundsRect();
    }
  } else {
    // Otherwise this is something like a scrollable div, just use the
    // bounds of this object itself.
    bounds = GetClippedRootFrameBoundsRect();
  }

  // Scroll by 80% of one page, or 100% for page scrolls.
  int page_x, page_y;
  if (is_page_scroll) {
    page_x = std::max(bounds.width(), 1);
    page_y = std::max(bounds.height(), 1);
  } else {
    page_x = std::max(bounds.width() * 4 / 5, 1);
    page_y = std::max(bounds.height() * 4 / 5, 1);
  }

  if (direction == FORWARD) {
    direction = y_max > y_min ? DOWN : RIGHT;
  }
  if (direction == BACKWARD) {
    direction = y_max > y_min ? UP : LEFT;
  }

  int x = x_initial;
  int y = y_initial;
  switch (direction) {
    case UP:
      if (y_initial == y_min) {
        return false;
      }
      y = std::clamp(y_initial - page_y, y_min, y_max);
      break;
    case DOWN:
      if (y_initial == y_max) {
        return false;
      }
      y = std::clamp(y_initial + page_y, y_min, y_max);
      break;
    case LEFT:
      if (x_initial == x_min) {
        return false;
      }
      x = std::clamp(x_initial - page_x, x_min, x_max);
      break;
    case RIGHT:
      if (x_initial == x_max) {
        return false;
      }
      x = std::clamp(x_initial + page_x, x_min, x_max);
      break;
    default:
      NOTREACHED();
  }

  manager()->SetScrollOffset(*this, gfx::Point(x, y));
  return true;
}

// Given arbitrary old_value_ and new_value_, we must come up with reasonable
// edit metrics. Although edits like "apple" > "apples" are typical, anything
// is possible, such as "apple" > "applesauce", "apple" > "boot", or "" >
// "supercalifragilisticexpialidocious". So we consider old_value_ to be of the
// form AXB and new_value_ to be of the form AYB, where X and Y are the pieces
// that don't match. We take the X to be the "removed" characters and Y to be
// the "added" characters.
//
// The above diff-based text change calculation is effective, except for text
// committed by CJKV IMEs. For these IMEs, the actual text change for
// accessibility services is the entire committed string, which may not align
// with a minimal character-level diff. For example, if a composition "はn"
// results in "はな", the committed text is "はな", not just "な".
// Given: |' (cursor location in composition), X' (prior composition text),
// | (cursor location after commit), X (committed text), A (prefix text),
// B (postfix text) where the old value is A|'X'B, and the new value is AX|B,
// the indices are derived as follows:
// * fromIndex = location(|') = location(|) - len(X)
// * addedCount = len(X)
// * removedCount = len(X') = len(A|'X'B) - (len(AX|B) - len(X))
std::optional<BrowserAccessibilityAndroid::TextChange>
BrowserAccessibilityAndroid::TryGetImeCommittedTextChange() const {
  int committed_text_length =
      node()->GetIntAttribute(ax::mojom::IntAttribute::kCommittedTextLength);
  if (committed_text_length <= 0) {
    return std::nullopt;
  }

  int selection_start = GetSelectionStart();
  if (selection_start < committed_text_length) {
    return std::nullopt;
  }

  const size_t committed_len = static_cast<size_t>(committed_text_length);
  const size_t commit_end = static_cast<size_t>(selection_start);
  if (commit_end > new_value_.length()) {
    return std::nullopt;
  }

  // `old_value_` is `A + X' + B` and `new_value_` is `A + X + B`, where
  // `len(A) == from_index`, `len(X) == committed_len`, and
  // `len(B) == new_value_.length() - commit_end`.
  const size_t from_index = commit_end - committed_len;
  // `unchanged_len` is `len(A + B)`.
  const size_t unchanged_len = new_value_.length() - committed_len;
  if (old_value_.length() < unchanged_len) {
    // Earlier keystrokes coalesced into this update before the IME commit, so
    // `committed_len` cannot account for the full delta without producing a
    // negative removed count. Fall back to prefix/suffix diffing across all
    // three getters so the event remains consistent.
    return std::nullopt;
  }

  const size_t removed_count = old_value_.length() - unchanged_len;
  const size_t suffix_len = new_value_.length() - commit_end;
  // Verify prefix (`A`) and suffix (`B`) are unchanged.
  if (!AreSpansEquivalentForTextDiff(old_value_, 0, new_value_, 0,
                                     from_index) ||
      !AreSpansEquivalentForTextDiff(old_value_, from_index + removed_count,
                                     new_value_, commit_end, suffix_len)) {
    return std::nullopt;
  }

  return TextChange{
      .from_index = static_cast<int>(from_index),
      .added_count = committed_text_length,
      .removed_count = static_cast<int>(removed_count),
  };
}

int BrowserAccessibilityAndroid::GetTextChangeFromIndex() const {
  if (std::optional<TextChange> ime_change = TryGetImeCommittedTextChange()) {
    return ime_change->from_index;
  }

  // This is len(A)
  return CommonPrefixLength(old_value_, new_value_);
}

int BrowserAccessibilityAndroid::GetTextChangeAddedCount() const {
  if (std::optional<TextChange> ime_change = TryGetImeCommittedTextChange()) {
    return ime_change->added_count;
  }

  // This is len(AYB) - (len(A) + len(B)), or len(Y), the added characters.
  return new_value_.length() - CommonEndLengths(old_value_, new_value_);
}

int BrowserAccessibilityAndroid::GetTextChangeRemovedCount() const {
  if (std::optional<TextChange> ime_change = TryGetImeCommittedTextChange()) {
    return ime_change->removed_count;
  }

  // This is len(AXB) - (len(A) + len(B)), or len(X), the removed characters.
  return old_value_.length() - CommonEndLengths(old_value_, new_value_);
}

// static
size_t BrowserAccessibilityAndroid::CommonPrefixLength(
    const std::u16string& a,
    const std::u16string& b) {
  size_t a_len = a.length();
  size_t b_len = b.length();
  size_t i = 0;
  while (i < a_len && i < b_len &&
         AreCharactersEquivalentForTextDiff(a[i], b[i])) {
    i++;
  }
  return i;
}

// static
size_t BrowserAccessibilityAndroid::CommonSuffixLength(
    const std::u16string& a,
    const std::u16string& b) {
  size_t a_len = a.length();
  size_t b_len = b.length();
  size_t i = 0;
  while (
      i < a_len && i < b_len &&
      AreCharactersEquivalentForTextDiff(a[a_len - i - 1], b[b_len - i - 1])) {
    i++;
  }
  return i;
}

// TODO(nektar): Merge this function with
// |BrowserAccessibilityCocoa::computeTextEdit|.
//
// static
size_t BrowserAccessibilityAndroid::CommonEndLengths(const std::u16string& a,
                                                     const std::u16string& b) {
  size_t prefix_len = CommonPrefixLength(a, b);
  // Remove the matching prefix before finding the suffix. Otherwise, if
  // old_value_ is "a" and new_value_ is "aa", "a" will be double-counted as
  // both a prefix and a suffix of "aa".
  std::u16string a_body = a.substr(prefix_len, std::string::npos);
  std::u16string b_body = b.substr(prefix_len, std::string::npos);
  size_t suffix_len = CommonSuffixLength(a_body, b_body);
  return prefix_len + suffix_len;
}

std::u16string BrowserAccessibilityAndroid::GetTextChangeBeforeText() const {
  return old_value_;
}

int BrowserAccessibilityAndroid::GetSelectionStart() const {
  int sel_start = 0;
  if (IsAtomicTextField() &&
      GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart, &sel_start)) {
    return sel_start;
  }
  ui::AXSelection unignored_selection =
      manager()->ax_tree()->GetUnignoredSelection();
  int32_t anchor_id = unignored_selection.anchor_object_id;
  BrowserAccessibility* anchor_object = manager()->GetFromID(anchor_id);
  if (!anchor_object) {
    return ui::kAXAndroidUndefinedSelectionIndex;
  }

  AXPosition position = anchor_object->CreatePositionAt(
      unignored_selection.anchor_offset, unignored_selection.anchor_affinity);
  if (position->IsTreePosition()) {
    position = position->AsTextPosition();
  }
  while (position->GetAnchor() && position->GetAnchor() != node()) {
    position = position->CreateParentPosition();
  }

  return !position->IsNullPosition() ? position->text_offset() : 0;
}

int BrowserAccessibilityAndroid::GetSelectionEnd() const {
  int sel_end = 0;
  if (IsAtomicTextField() &&
      GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd, &sel_end)) {
    return sel_end;
  }

  ui::AXSelection unignored_selection =
      manager()->ax_tree()->GetUnignoredSelection();
  int32_t focus_id = unignored_selection.focus_object_id;
  BrowserAccessibility* focus_object = manager()->GetFromID(focus_id);
  if (!focus_object) {
    return ui::kAXAndroidUndefinedSelectionIndex;
  }

  AXPosition position = focus_object->CreatePositionAt(
      unignored_selection.focus_offset, unignored_selection.focus_affinity);
  if (position->IsTreePosition()) {
    position = position->AsTextPosition();
  }
  while (position->GetAnchor() && position->GetAnchor() != node()) {
    position = position->CreateParentPosition();
  }

  return !position->IsNullPosition() ? position->text_offset() : 0;
}

int BrowserAccessibilityAndroid::GetEditableTextLength() const {
  if (IsTextField()) {
    return static_cast<int>(GetValueForControl().size());
  }
  return 0;
}

int BrowserAccessibilityAndroid::AndroidInputType() const {
  if (!HasStringAttribute(ax::mojom::StringAttribute::kInputType)) {
    return ANDROID_TEXT_INPUTTYPE_TYPE_NULL;
  }

  if (!node()->HasStringAttribute(ax::mojom::StringAttribute::kInputType)) {
    return ANDROID_TEXT_INPUTTYPE_TYPE_TEXT;
  }

  const std::string& type =
      node()->GetStringAttribute(ax::mojom::StringAttribute::kInputType);
  if (type.empty() || type == "text" || type == "search") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_TEXT;
  } else if (type == "date") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME_DATE;
  } else if (type == "datetime" || type == "datetime-local") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME;
  } else if (type == "email") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_WEB_EMAIL;
  } else if (type == "month") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME_DATE;
  } else if (type == "number") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_NUMBER;
  } else if (type == "password") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_WEB_PASSWORD;
  } else if (type == "tel") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_PHONE;
  } else if (type == "time") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME_TIME;
  } else if (type == "url") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_TEXT_URI;
  } else if (type == "week") {
    return ANDROID_TEXT_INPUTTYPE_TYPE_DATETIME;
  }
  return ANDROID_TEXT_INPUTTYPE_TYPE_NULL;
}

int BrowserAccessibilityAndroid::AndroidLiveRegionType() const {
  std::string live =
      GetStringAttribute(ax::mojom::StringAttribute::kLiveStatus);
  if (live == "polite") {
    return ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_POLITE;
  } else if (live == "assertive") {
    return ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_ASSERTIVE;
  }
  return ANDROID_VIEW_VIEW_ACCESSIBILITY_LIVE_REGION_NONE;
}

int BrowserAccessibilityAndroid::AndroidRangeType() const {
  return ANDROID_VIEW_ACCESSIBILITY_RANGE_TYPE_FLOAT;
}

std::optional<int> BrowserAccessibilityAndroid::RowCount() const {
  if (!IsCollection()) {
    return std::nullopt;
  }

  if (GetSetSize()) {
    return *GetSetSize();
  }

  return node()->GetTableDomRowCount();
}

std::optional<int> BrowserAccessibilityAndroid::ColumnCount() const {
  if (!IsCollection()) {
    return std::nullopt;
  }
  std::optional<int> ax_cols = node()->GetTableDomColCount();
  if (GetRole() == ax::mojom::Role::kList ||
      GetRole() == ax::mojom::Role::kListBox ||
      GetRole() == ax::mojom::Role::kMenu ||
      GetRole() == ax::mojom::Role::kMenuBar ||
      GetRole() == ax::mojom::Role::kMenuListPopup ||
      GetRole() == ax::mojom::Role::kTabList) {
    // For <ol> and <ul> elements on Android (e.g. role kList, kListBox, kMenu,
    // kMenuBar and kMenuListPopup), the AX code may consider these 0 columns
    // (or more if the element is inside of a table), but on Android they are 1.
    ax_cols = 1;
  }

  return ax_cols;
}

std::optional<int> BrowserAccessibilityAndroid::RowIndex() const {
  std::optional<int> pos_in_set = GetPosInSet();
  if (pos_in_set && pos_in_set > 0) {
    return *pos_in_set - 1;
  }
  return node()->GetTableCellDomRowIndex();
}

std::optional<int> BrowserAccessibilityAndroid::RowSpan() const {
  std::optional<int> ax_row_span = node()->GetTableCellDomRowSpan();
  if (GetRole() == ax::mojom::Role::kListItem ||
      GetRole() == ax::mojom::Role::kListBoxOption) {
    // For <ol> and <ul> elements on Android (e.g. role kListItem), the AX
    // code will consider these 0 span, but on Android they are 1.
    CHECK(!ax_row_span.has_value(), base::NotFatalUntil::M159);
    ax_row_span = 1;
  }
  return ax_row_span;
}

std::optional<int> BrowserAccessibilityAndroid::ColumnIndex() const {
  return node()->GetTableCellDomColIndex();
}

std::optional<int> BrowserAccessibilityAndroid::ColumnSpan() const {
  std::optional<int> ax_col_span = node()->GetTableCellDomColSpan();
  if (GetRole() == ax::mojom::Role::kListItem ||
      GetRole() == ax::mojom::Role::kListBoxOption) {
    // For <ol> and <ul> elements on Android (e.g. role kListItem), the AX
    // code will consider these 0 span, but on Android they are 1.
    CHECK(!ax_col_span.has_value(), base::NotFatalUntil::M159);
    ax_col_span = 1;
  }

  return ax_col_span;
}

BrowserAccessibilityAndroid::AndroidSortDirection
BrowserAccessibilityAndroid::GetSortDirection() const {
  if (!HasIntAttribute(ax::mojom::IntAttribute::kSortDirection)) {
    return ANDROID_SORT_DIRECTION_NONE;
  }
  CHECK(IsTableHeader());

  auto sort_direction = static_cast<ax::mojom::SortDirection>(
      GetIntAttribute(ax::mojom::IntAttribute::kSortDirection));

  switch (sort_direction) {
    case ax::mojom::SortDirection::kAscending:
      return ANDROID_SORT_DIRECTION_ASCENDING;
    case ax::mojom::SortDirection::kDescending:
      return ANDROID_SORT_DIRECTION_DESCENDING;
    case ax::mojom::SortDirection::kOther:
      return ANDROID_SORT_DIRECTION_OTHER;
    case ax::mojom::SortDirection::kUnsorted:
      return ANDROID_SORT_DIRECTION_NONE;
    case ax::mojom::SortDirection::kNone:
      NOTREACHED();
  }
  return ANDROID_SORT_DIRECTION_NONE;
}

float BrowserAccessibilityAndroid::RangeMin() const {
  return GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange);
}

float BrowserAccessibilityAndroid::RangeMax() const {
  return GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange);
}

float BrowserAccessibilityAndroid::RangeCurrentValue() const {
  return GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange);
}

void BrowserAccessibilityAndroid::GetGranularityBoundaries(
    int granularity,
    std::vector<int32_t>* starts,
    std::vector<int32_t>* ends,
    int offset) {
  switch (granularity) {
    case ANDROID_ACCESSIBILITY_NODE_INFO_MOVEMENT_GRANULARITY_LINE:
      GetLineBoundaries(starts, ends, offset);
      break;
    case ANDROID_ACCESSIBILITY_NODE_INFO_MOVEMENT_GRANULARITY_WORD:
      GetWordBoundaries(starts, ends, offset);
      break;
    default:
      NOTREACHED();
  }
}

void BrowserAccessibilityAndroid::GetLineBoundaries(
    std::vector<int32_t>* line_starts,
    std::vector<int32_t>* line_ends,
    int offset) {
  // If this node has no children, treat it as all one line.
  if (HasTextContent() && !InternalChildCount()) {
    line_starts->push_back(offset);
    line_ends->push_back(offset + GetTextContentLengthUTF16());
  }

  // If this is a static text node, get the line boundaries from the
  // inline text boxes if possible.
  if (GetRole() == ax::mojom::Role::kStaticText) {
    BrowserAccessibilityAndroid* previous_child = nullptr;
    for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
      BrowserAccessibilityAndroid* child =
          static_cast<BrowserAccessibilityAndroid*>(it.get());
      CHECK_EQ(ax::mojom::Role::kInlineTextBox, child->GetRole());
      if (!previous_child) {
        line_starts->push_back(offset);
      } else {
        // Having no next-on-line link from Blink indicates a line break.
        bool is_line_break =
            previous_child->GetIntAttribute(
                ax::mojom::IntAttribute::kNextOnLineId) != child->GetId();
        if (is_line_break) {
          line_ends->push_back(offset);
          line_starts->push_back(offset);
        }
      }
      offset += child->GetTextContentLengthUTF16();
      previous_child = child;
    }
    line_ends->push_back(offset);
    return;
  }

  // Otherwise, call GetLineBoundaries recursively on the children.
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(it.get());
    child->GetLineBoundaries(line_starts, line_ends, offset);
    offset += child->GetTextContentLengthUTF16();
  }
}

void BrowserAccessibilityAndroid::GetWordBoundaries(
    std::vector<int32_t>* word_starts,
    std::vector<int32_t>* word_ends,
    int offset) {
  if (GetRole() == ax::mojom::Role::kInlineTextBox) {
    base::span<const int32_t> starts =
        GetIntListAttribute(ax::mojom::IntListAttribute::kWordStarts);
    base::span<const int32_t> ends =
        GetIntListAttribute(ax::mojom::IntListAttribute::kWordEnds);
    for (size_t i = 0; i < starts.size(); ++i) {
      word_starts->push_back(offset + starts[i]);
      word_ends->push_back(offset + ends[i]);
    }
    return;
  }

  std::u16string concatenated_text;
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(it.get());
    concatenated_text += child->GetTextContentUTF16();
  }

  std::u16string text = GetTextContentUTF16();
  if (text.empty()) {
    return;
  }

  if (concatenated_text == text) {
    // Great - this node is just the concatenation of its children, so
    // we can get the word boundaries recursively.
    for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
      BrowserAccessibilityAndroid* child =
          static_cast<BrowserAccessibilityAndroid*>(it.get());
      child->GetWordBoundaries(word_starts, word_ends, offset);
      offset += child->GetTextContentLengthUTF16();
    }
  } else {
    // This node has its own accessible text that doesn't match its
    // visible text - like alt text for an image or something with an
    // aria-label, so split the text into words locally.
    base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
    if (!iter.Init()) {
      return;
    }
    while (iter.Advance()) {
      if (iter.IsWord()) {
        word_starts->push_back(offset + iter.prev());
        word_ends->push_back(offset + iter.pos());
      }
    }
  }
}

std::u16string BrowserAccessibilityAndroid::GetTargetUrl() const {
  if (ui::IsImageOrVideo(GetRole()) || ui::IsLink(GetRole())) {
    return GetString16Attribute(ax::mojom::StringAttribute::kUrl);
  }

  return {};
}

void BrowserAccessibilityAndroid::GetSuggestions(
    std::vector<int>* suggestion_starts,
    std::vector<int>* suggestion_ends) const {
  CHECK(suggestion_starts, base::NotFatalUntil::M159);
  CHECK(suggestion_ends, base::NotFatalUntil::M159);

  if (!IsTextField()) {
    return;
  }

  // TODO(accessibility): using FindTextOnlyObjectsInRange or NextInTreeOrder
  // doesn't work because Android's IsLeaf
  // implementation deliberately excludes a lot of nodes. We need a version of
  // FindTextOnlyObjectsInRange and/or NextInTreeOrder that only walk
  // the internal tree.
  BrowserAccessibility* node = InternalGetFirstChild();
  int start_offset = 0;
  while (node && node != this) {
    if (node->IsText()) {
      base::span<const int32_t> marker_types =
          node->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes);
      if (!marker_types.empty()) {
        base::span<const int32_t> marker_starts = node->GetIntListAttribute(
            ax::mojom::IntListAttribute::kMarkerStarts);
        base::span<const int32_t> marker_ends =
            node->GetIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds);

        for (size_t i = 0; i < marker_types.size(); ++i) {
          // On Android, both spelling errors and alternatives from dictation
          // are both encoded as suggestions.
          if (!(marker_types[i] &
                static_cast<int32_t>(ax::mojom::MarkerType::kSuggestion))) {
            continue;
          }

          int suggestion_start = start_offset + marker_starts[i];
          int suggestion_end = start_offset + marker_ends[i];
          suggestion_starts->push_back(suggestion_start);
          suggestion_ends->push_back(suggestion_end);
        }
      }
      start_offset += node->GetTextContentLengthUTF16();
    }

    // Implementation of NextInTreeOrder, but walking the internal tree.
    if (node->InternalChildCount()) {
      node = node->InternalGetFirstChild();
    } else {
      while (node && node != this) {
        BrowserAccessibility* sibling = node->InternalGetNextSibling();
        if (sibling) {
          node = sibling;
          break;
        }

        node = node->InternalGetParent();
      }
    }
  }
}

bool BrowserAccessibilityAndroid::HasAriaCurrent() const {
  if (!HasIntAttribute(ax::mojom::IntAttribute::kAriaCurrentState)) {
    return false;
  }

  auto current = static_cast<ax::mojom::AriaCurrentState>(
      GetIntAttribute(ax::mojom::IntAttribute::kAriaCurrentState));

  return current != ax::mojom::AriaCurrentState::kNone &&
         current != ax::mojom::AriaCurrentState::kFalse;
}

bool BrowserAccessibilityAndroid::HasNonEmptyValue() const {
  return IsTextField() && !GetValueForControl().empty();
}

bool BrowserAccessibilityAndroid::HasCharacterLocations() const {
  if (GetRole() == ax::mojom::Role::kStaticText) {
    return true;
  }

  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    if (static_cast<BrowserAccessibilityAndroid*>(it.get())
            ->HasCharacterLocations()) {
      return true;
    }
  }
  return false;
}

bool BrowserAccessibilityAndroid::HasLayoutBasedActions() const {
  const auto default_action_verb = GetData().GetDefaultActionVerb();
  return default_action_verb ==
    ax::mojom::DefaultActionVerb::kClickInHitTest ||
          default_action_verb ==
            ax::mojom::DefaultActionVerb::kClickNotInHitTest;
}


bool BrowserAccessibilityAndroid::HasImage() const {
  if (ui::IsImageOrVideo(GetRole())) {
    return true;
  }

  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    if (static_cast<BrowserAccessibilityAndroid*>(it.get())->HasImage()) {
      return true;
    }
  }
  return false;
}

ui::BrowserAccessibility*
BrowserAccessibilityAndroid::PlatformGetLowestPlatformAncestor() const {
  ui::BrowserAccessibility* current_object =
      const_cast<BrowserAccessibilityAndroid*>(this);
  ui::BrowserAccessibility* lowest_unignored_node = current_object;
  if (lowest_unignored_node->IsIgnored()) {
    lowest_unignored_node = lowest_unignored_node->PlatformGetParent();
  }
  if (!lowest_unignored_node) {
    return current_object;
  }
  CHECK(!lowest_unignored_node->IsIgnored())
      << "`BrowserAccessibility::PlatformGetParent()` should return either an "
         "unignored object or nullptr.";

  ui::BrowserAccessibility* highest_leaf_node = lowest_unignored_node;
  // For the purposes of this method, a leaf node does not include leaves in the
  // internal accessibility tree, only in the platform exposed tree.
  for (ui::BrowserAccessibility* ancestor_node = lowest_unignored_node;
       ancestor_node; ancestor_node = ancestor_node->PlatformGetParent()) {
    if (ancestor_node->IsLeaf()) {
      highest_leaf_node = ancestor_node;
    }
  }
  return highest_leaf_node;
}

bool BrowserAccessibilityAndroid::HasOnlyTextChildren() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    if (!it->IsText()) {
      return false;
    }
  }
  return true;
}

bool BrowserAccessibilityAndroid::HasOnlyTextAndImageChildren() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibility* child = it.get();
    if (!child->IsText() && !ui::IsImageOrVideo(child->GetRole())) {
      return false;
    }
  }
  return true;
}

bool BrowserAccessibilityAndroid::HasListMarkerChild() const {
  // This is called from IsLeaf, so don't call PlatformChildCount
  // from within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    if (it->GetRole() == ax::mojom::Role::kListMarker) {
      return true;
    }
  }
  return false;
}

bool BrowserAccessibilityAndroid::HasOnlyTextAndGenericDescendants() const {
  // This is called from `IsLeaf`, so don't call `PlatformChildCount` from
  // within this!
  for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd(); ++it) {
    BrowserAccessibility* child = it.get();
    if (child->IsFocusable() || child->HasState(ax::mojom::State::kFocusable)) {
      return false;
    }

    const ax::mojom::Role role = child->GetRole();
    if (ui::IsControl(role) || ui::IsLink(role) ||
        role == ax::mojom::Role::kHeading || role == ax::mojom::Role::kTable ||
        ui::IsTableLike(role)) {
      return false;
    }

    if (role == ax::mojom::Role::kGenericContainer) {
      if (!static_cast<const BrowserAccessibilityAndroid*>(child)
               ->HasOnlyTextAndGenericDescendants()) {
        return false;
      }
    } else if (!child->IsText()) {
      return false;
    }
  }
  return true;
}

bool BrowserAccessibilityAndroid::ShouldPromoteValueToTextProperty(
    const std::u16string& value) const {
  switch (GetRole()) {
    case ax::mojom::Role::kDate:
    case ax::mojom::Role::kDateTime:
    case ax::mojom::Role::kInputTime:
      return true;
    case ax::mojom::Role::kSpinButton:
      return IsTextField();
    case ax::mojom::Role::kColorWell:
      return false;
    default:
      break;
  }

  if (GetData().IsRangeValueSupported()) {
    return false;
  } else if (!value.empty()) {
    return true;
  }

  if (IsTextField()) {
    return true;
  }

  if (ui::IsComboBox(GetRole())) {
    return true;
  }

  if (GetRole() == ax::mojom::Role::kPopUpButton &&
      !GetValueForControl().empty()) {
    return true;
  }

  return false;
}

bool BrowserAccessibilityAndroid::CanFireEvents() const {
  return !IsIgnored() && !IsChildOfLeaf();
}

void BrowserAccessibilityAndroid::OnDataChanged() {
  BrowserAccessibility::OnDataChanged();

  if (IsTextField()) {
    std::u16string value = GetValueForControl();
    if (value != new_value_) {
      old_value_ = new_value_;
      new_value_ = value;
    }
  }

  auto* manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(this->manager());
  manager->ClearNodeInfoCacheForGivenId(GetUniqueId());
  name_to_cache_.reset();

  if (BrowserAccessibilityAndroid* parent =
          static_cast<BrowserAccessibilityAndroid*>(PlatformGetParent())) {
    manager->ClearNodeInfoCacheForGivenId(parent->GetUniqueId());
  }
}

int BrowserAccessibilityAndroid::CountChildrenWithRole(
    ax::mojom::Role role) const {
  int count = 0;
  for (const auto& child : PlatformChildren()) {
    if (child.GetRole() == role) {
      count++;
    }
  }
  return count;
}

std::u16string
BrowserAccessibilityAndroid::GetAndroidContentInvalidErrorMessage() const {
  if (!IsContentInvalid()) {
    return std::u16string();
  }

  int message_id = -1;
  switch (GetData().GetInvalidState()) {
    case ax::mojom::InvalidState::kNone:
    case ax::mojom::InvalidState::kFalse:
      // No error message necessary
      break;

    case ax::mojom::InvalidState::kTrue:
      message_id = CONTENT_INVALID_TRUE;
      // Handle Grammar or Spelling errors.
      // TODO(accessibility): using FindTextOnlyObjectsInRange or
      // NextInTreeOrder doesn't work because Android's IsLeaf implementation
      // deliberately excludes a lot of nodes.
      for (auto it = InternalChildrenBegin(); it != InternalChildrenEnd();
           ++it) {
        BrowserAccessibilityAndroid* child =
            static_cast<BrowserAccessibilityAndroid*>(it.get());
        if (child->IsText()) {
          base::span<const int32_t> marker_types = child->GetIntListAttribute(
              ax::mojom::IntListAttribute::kMarkerTypes);

          for (int marker_type : marker_types) {
            if (marker_type &
                static_cast<int32_t>(ax::mojom::MarkerType::kSpelling)) {
              message_id = CONTENT_INVALID_SPELLING;
              break;
            } else if (marker_type &
                       static_cast<int32_t>(ax::mojom::MarkerType::kGrammar)) {
              message_id = CONTENT_INVALID_GRAMMAR;
              break;
            }
          }
        }
      }
      break;
  }

  std::vector<std::u16string> error_messages;
  if (message_id != -1) {
    error_messages.push_back(GetLocalizedString(message_id));
  }

  for (int error_message_id :
       GetIntListAttribute(ax::mojom::IntListAttribute::kErrormessageIds)) {
    BrowserAccessibility* node = manager()->GetFromID(error_message_id);
    if (!node) {
      continue;
    }

    const auto& name =
        node->HasStringAttribute(ax::mojom::StringAttribute::kName)
            ? node->GetString16Attribute(ax::mojom::StringAttribute::kName)
            : node->GetTextContentUTF16();
    if (name.empty()) {
      continue;
    }

    error_messages.push_back(name);
  }

  return base::JoinString(error_messages, u" ");
}

BrowserAccessibilityAndroid::AndroidNameTo
BrowserAccessibilityAndroid::ComputeAndroidNameTo() const {
  if (name_to_cache_.has_value()) {
    return name_to_cache_.value();
  }

  switch (GetNameFrom()) {
    case ax::mojom::NameFrom::kAttribute:
      // A non-visible name from an attribute must *not* be mapped to the
      // visible text property.

      if (ui::IsContainerOnAndroid(GetRole())) {
        name_to_cache_ = AndroidNameTo::kContainerTitle;
      } else if (ui::IsImage(GetRole())) {
        // An image's alt text is its contentDescription.
        name_to_cache_ = AndroidNameTo::kContentDescription;
      } else if (ui::SupportsNamingWithChildContent(GetRole())) {
        // TODO(crbug.com/438478760): Revisit kNameFromAttribute mapping to
        // contentDescription logic.
        name_to_cache_ = AndroidNameTo::kContentDescription;
      } else if (ShouldPopulateSupplementalDescriptionApi()) {
        name_to_cache_ = AndroidNameTo::kSupplementalDescription;
      } else {
        // TODO(accessibility): remove this path once we roll out supplemental
        // descriptions.
        name_to_cache_ = AndroidNameTo::kText;
      }
      break;
    case ax::mojom::NameFrom::kCaption:
    case ax::mojom::NameFrom::kRelatedElement:
      if (ui::IsContainerOnAndroid(GetRole())) {
        name_to_cache_ = AndroidNameTo::kContainerTitle;
      } else if (::features::IsAccessibilityLabeledByEnabled() &&
                 GetData().HasIntListAttribute(
                     ax::mojom::IntListAttribute::kLabelledbyIds)) {
        name_to_cache_ = AndroidNameTo::kLabeledBy;
      } else if (ShouldPopulateSupplementalDescriptionApi()) {
        // Fallback to supplemental description when labeledBy cannot be used.
        name_to_cache_ = AndroidNameTo::kSupplementalDescription;
      } else {
        name_to_cache_ = AndroidNameTo::kText;
      }
      break;
    case ax::mojom::NameFrom::kAttributeExplicitlyEmpty:
    case ax::mojom::NameFrom::kCssAltText:
    case ax::mojom::NameFrom::kPopoverTarget:
    case ax::mojom::NameFrom::kInterestFor:
      name_to_cache_ = AndroidNameTo::kContentDescription;
      break;
    case ax::mojom::NameFrom::kNone:
    case ax::mojom::NameFrom::kContents:
    case ax::mojom::NameFrom::kPlaceholder:
    case ax::mojom::NameFrom::kProhibited:
    case ax::mojom::NameFrom::kProhibitedAndRedundant:
    case ax::mojom::NameFrom::kTitle:
    case ax::mojom::NameFrom::kValue:
      // If the accessible name comes from the node's content (e.g., inner
      // text)
      //    and not a specific attribute (like aria-label), it's considered
      //    part of the main text.
      // TODO(accessibility): Revisit the logic of mapping attributes to text.
      // For example, relatedElement's name may not be appropriate for the text
      // property and needs to be fixed. For now, let them fall through the
      // default case and return to map to the text property.

      // For images, the generated annotation should map to contentDescription.
      if (ui::IsImage(GetRole()) && !GetImageAnnotationText().empty()) {
        name_to_cache_ = AndroidNameTo::kContentDescription;
      } else if (GetRole() == ax::mojom::Role::kCanvas &&
                 !GetCanvasAnnotationText().empty() &&
                 GetNameAsString16().empty()) {
        name_to_cache_ = AndroidNameTo::kContentDescription;
      } else {
        name_to_cache_ = AndroidNameTo::kText;
      }
      break;
  }
  return name_to_cache_.value();
}

std::u16string BrowserAccessibilityAndroid::GetImageAnnotationText() const {
  auto* manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(this->manager());

  if (!manager->ShouldAllowImageDescriptions()) {
    return std::u16string();
  }

  auto status = GetData().GetImageAnnotationStatus();
  switch (status) {
    case ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation:
    case ax::mojom::ImageAnnotationStatus::kAnnotationPending:
    case ax::mojom::ImageAnnotationStatus::kAnnotationEmpty:
    case ax::mojom::ImageAnnotationStatus::kAnnotationAdult:
    case ax::mojom::ImageAnnotationStatus::kAnnotationProcessFailed:
      return GetLocalizedStringForImageAnnotationStatus(status);

    case ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded:
      return GetString16Attribute(ax::mojom::StringAttribute::kImageAnnotation);

    case ax::mojom::ImageAnnotationStatus::kNone:
    case ax::mojom::ImageAnnotationStatus::kWillNotAnnotateDueToScheme:
    case ax::mojom::ImageAnnotationStatus::kIneligibleForAnnotation:
    case ax::mojom::ImageAnnotationStatus::kSilentlyEligibleForAnnotation:
      return std::u16string();
  }
}

std::u16string BrowserAccessibilityAndroid::GetCanvasAnnotationText() const {
  if (GetRole() == ax::mojom::Role::kCanvas) {
    return GetString16Attribute(ax::mojom::StringAttribute::kCanvasAnnotation);
  }
  return std::u16string();
}

bool BrowserAccessibilityAndroid::ShouldInformUserAboutUnlabeledImage(
    ax::mojom::ImageAnnotationStatus status) const {
  switch (status) {
    case ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation:
    case ax::mojom::ImageAnnotationStatus::kAnnotationPending:
    case ax::mojom::ImageAnnotationStatus::kAnnotationEmpty:
    case ax::mojom::ImageAnnotationStatus::kAnnotationAdult:
    case ax::mojom::ImageAnnotationStatus::kAnnotationProcessFailed:
      return true;
    // TODO(crbug.com/523282396): audit the root causes for the statuses
    // below.
    case ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded:
    case ax::mojom::ImageAnnotationStatus::kNone:
    case ax::mojom::ImageAnnotationStatus::kWillNotAnnotateDueToScheme:
    case ax::mojom::ImageAnnotationStatus::kIneligibleForAnnotation:
    case ax::mojom::ImageAnnotationStatus::kSilentlyEligibleForAnnotation:
      return false;
  }
}

std::optional<std::u16string>
BrowserAccessibilityAndroid::GetPopupRoleDescription(
    ax::mojom::HasPopup has_popup) const {
  switch (has_popup) {
    case ax::mojom::HasPopup::kTrue:
    case ax::mojom::HasPopup::kMenu:
      return GetLocalizedString(IDS_AX_ROLE_POP_UP_BUTTON_MENU);
    case ax::mojom::HasPopup::kDialog:
      return GetLocalizedString(IDS_AX_ROLE_POP_UP_BUTTON_DIALOG);
    case ax::mojom::HasPopup::kListbox:
    case ax::mojom::HasPopup::kTree:
    case ax::mojom::HasPopup::kGrid:
      return GetLocalizedString(IDS_AX_ROLE_POP_UP_BUTTON);
    case ax::mojom::HasPopup::kFalse:
      return std::nullopt;
  }
}

std::u16string
BrowserAccessibilityAndroid::GenerateAccessibilityNodeInfoString() const {
  auto* manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(this->manager());
  return manager->GenerateAccessibilityNodeInfoString(GetUniqueId());
}

const std::string& BrowserAccessibilityAndroid::GetMathTag() const {
  if (!ui::IsMath(GetRole())) {
    return base::EmptyString();
  }
  return GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag);
}

const std::string& BrowserAccessibilityAndroid::GetMathIntent() const {
  return GetStringAttribute(ax::mojom::StringAttribute::kMathIntent);
}

const std::string& BrowserAccessibilityAndroid::GetMathArg() const {
  return GetStringAttribute(ax::mojom::StringAttribute::kMathArg);
}

int BrowserAccessibilityAndroid::GetPaintOrder() const {
  return GetIntAttribute(ax::mojom::IntAttribute::kPaintOrder);
}

const std::vector<int> BrowserAccessibilityAndroid::GetLabelledByAndroidIds()
    const {
  if (!::features::IsAccessibilityLabeledByEnabled()) {
    return std::vector<int>();
  }
  std::vector<int32_t> ids = base::ToVector(GetData().GetIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));

  // If this is a table, check for a caption child that labels this table.
  if (GetRole() == ax::mojom::Role::kTable ||
      GetRole() == ax::mojom::Role::kGrid ||
      GetRole() == ax::mojom::Role::kTreeGrid) {
    if (GetNameFrom() == ax::mojom::NameFrom::kCaption) {
      ui::AXNode* caption = node()->GetTableCaption();
      if (caption) {
        ids.push_back(caption->id());
      }
    }
  }

  std::vector<int32_t> android_ids;
  android_ids.reserve(ids.size());
  for (const auto& id : ids) {
    // Convert AX ID to Android ID.
    ui::BrowserAccessibility* node = this->manager()->GetFromID(id);
    CHECK(node);
    android_ids.push_back(
        static_cast<BrowserAccessibilityAndroid*>(node)->GetUniqueId());
  }
  return android_ids;
}

void BrowserAccessibilityAndroid::EraseLeafCacheDataForNode() {
  GetLeafMap().erase(this);
}

bool BrowserAccessibilityAndroid::ShouldExposeEditableValue() const {
  if (base::FeatureList::IsEnabled(
          features::kAccessibilityExposeNonAtomicTextFieldChildren) &&
      HasState(ax::mojom::State::kEditable)) {
    return true;
  }

  // For now, only expose editable value for text field since talkback
  // only uses the editable value for `EditText`.
  return IsTextField();
}

}  // namespace content
