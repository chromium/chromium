// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/accessibility/web_contents_accessibility_base.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/fixed_array.h"
#include "content/browser/accessibility/browser_accessibility_android.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#include "content/browser/accessibility/browser_accessibility_state_impl_android.h"
#include "content/browser/accessibility/text_formatting_metrics_android.h"
#include "content/browser/android/render_widget_host_connector.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/common/content_features.h"
#include "net/base/data_url.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/accessibility_prefs.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_range.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_selection.h"
#include "ui/accessibility/ax_table_info.h"
#include "ui/accessibility/ax_tree_data.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/accessibility/platform/ax_android_constants.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/accessibility/platform/ax_style_data.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/accessibility/platform/one_shot_accessibility_tree_search.h"
#include "ui/events/android/motion_event_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/AccessibilityNodeInfoBuilder_jni.h"
#include "content/public/android/content_jni_headers/AccessibilityNodeInfoUtils_jni.h"
#include "content/public/android/content_jni_headers/FakeAndroidCache_jni.h"
#include "content/public/android/content_jni_headers/WebContentsAccessibilityImpl_jni.h"

using base::android::ToJavaIntArray;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace content {

namespace {

using RangePairs = ui::AXStyleData::RangePairs;

// Returns the manager of the main frame if `node` is the root of the main
// frame's accessibility tree (the node directly under the Android WebView),
// and nullptr otherwise. `IsRootFrameManager()` holds for every node of the
// main frame, so the node is also compared with the root of its manager.
BrowserAccessibilityManagerAndroid* GetRootManagerIfMainFrameRoot(
    const BrowserAccessibilityAndroid* node) {
  if (!node || !node->manager()->IsRootFrameManager() ||
      node != node->manager()->GetBrowserAccessibilityRoot()) {
    return nullptr;
  }
  return static_cast<BrowserAccessibilityManagerAndroid*>(node->manager());
}

// This map contains key value pairs of a string to a tree search predicate. The
// set of keys represents the ways in which an AT can navigate a page by HTML
// element (by next or previous navigation). A Java-side AT sends a key with a
// next/previous action request, and this map is used to map the string to the
// correct predicate.
using SearchKeyToPredicateMap =
    absl::flat_hash_map<std::u16string, ui::AccessibilityMatchPredicate>;

// Test-only helper for AreAllChildTreesLoadedForTesting(), mirroring the
// child-tree expectation predicate in dump_accessibility_browsertest_base.cc.
bool ShouldHaveChildTree(const ui::AXNode& node) {
  const ui::AXNodeData& data = node.data();
  if (data.GetRestriction() == ax::mojom::Restriction::kDisabled) {
    return false;
  }

  if (node.IsInvisibleOrIgnored()) {
    return false;
  }

  // Check kChildTreeId alongside ui::IsIframe() because an iframe with an ARIA
  // role (e.g. <iframe role="region">) won't have an iframe accessibility role.
  if (data.HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId)) {
    return true;
  }

  return ui::IsIframe(node.GetRole());
}

// Test-only helper for AreAllChildTreesLoadedForTesting() that recursively
// verifies all expected iframe/child trees are attached and loaded.
bool AreAllChildTreesLoaded(
    const ui::AXNode& node,
    const absl::flat_hash_map<const ui::AXTreeManager*, const FrameTreeNode*>&
        current_frame_nodes) {
  size_t num_children = node.GetChildCountCrossingTreeBoundary();
  if (!num_children && ShouldHaveChildTree(node)) {
    return false;
  }

  const ui::AXTreeManager* node_manager = node.GetManager();
  for (size_t i = 0; i < num_children; ++i) {
    const ui::AXNode* child = node.GetChildAtIndexCrossingTreeBoundary(i);
    if (!child) {
      return false;
    }
    const ui::AXTreeManager* child_manager = child->GetManager();
    if (!child_manager) {
      return false;
    }
    if (child_manager != node_manager) {
      const auto it = current_frame_nodes.find(child_manager);
      if (it == current_frame_nodes.end() ||
          !child_manager->GetTreeData().loaded) {
        return false;
      }
      const FrameTreeNode* frame_node = it->second;
      const GURL& expected_url = frame_node->current_url();
      if (!expected_url.is_empty() && !expected_url.IsAboutBlank() &&
          !expected_url.IsAboutSrcdoc() &&
          !frame_node->current_frame_host()->IsErrorDocument() &&
          child_manager->GetTreeData().url != expected_url.spec()) {
        return false;
      }
    }
    if (!AreAllChildTreesLoaded(*child, current_frame_nodes)) {
      return false;
    }
  }
  return true;
}

int GetMaxContentChangedEventsToFire() {
  if (base::FeatureList::IsEnabled(
          features::kAccessibilityRequestScopedContentChangedEvents)) {
    return features::kMaxContentChangedEventsToFireParam.Get();
  }
  return kMaxContentChangedEventsToFire;
}

static const char kHtmlTypeRow[] = "ROW";
static const char kHtmlTypeColumn[] = "COLUMN";
static const char kHtmlTypeRowBounds[] = "ROW_BOUNDS";
static const char kHtmlTypeColumnBounds[] = "COLUMN_BOUNDS";
static const char kHtmlTypeTableBounds[] = "TABLE_BOUNDS";

// IMPORTANT!
// These values are written to logs. Do not renumber or delete
// existing items; add new entries to the end of the list.
//
// LINT.IfChange
enum class AccessibilityPredicateType {
  // Used for a string we do not support/recognize.
  kUnknown = 0,

  // Used for an empty string, which is default and maps to
  // "IsInterestingOnAndroid".
  kDefault = 1,

  // Currently supported navigation types.
  kArticle = 2,
  kBlockQuote = 3,
  kButton = 4,
  kCheckbox = 5,
  kCombobox = 6,
  kControl = 7,
  kFocusable = 8,
  kFrame = 9,
  kGraphic = 10,
  kH1 = 11,
  kH2 = 12,
  kH3 = 13,
  kH4 = 14,
  kH5 = 15,
  kH6 = 16,
  kHeading = 17,
  kHeadingSame = 18,
  kLandmark = 19,
  kLink = 20,
  kList = 21,
  kListItem = 22,
  kLive = 23,
  kMain = 24,
  kMedia = 25,
  kParagraph = 26,
  kRadio = 27,
  kRadioGroup = 28,
  kSection = 29,
  kTable = 30,
  kTextfield = 31,
  kTextBold = 32,
  kTextItalic = 33,
  kTextUnderline = 34,
  kTree = 35,
  kUnvisitedLink = 36,
  kVisitedLink = 37,
  kRow = 38,
  kColumn = 39,
  kRowBounds = 40,
  kColumnBounds = 41,
  kTableBounds = 42,

  // Max value, must always be equal to the largest entry logged, remember to
  // increment.
  kMaxValue = 42
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:AccessibilityPredicateType)

// This map contains key value pairs of a string to an internal enum identifying
// a tree search predicate. A Java-side AT sends a key with a next/previous
// action request, and this map is used to map the string to an enum so we can
// log a histogram.
using PredicateToEnumMap =
    absl::flat_hash_map<std::u16string, AccessibilityPredicateType>;

// This predicate function is used to find "matches" in the
// OneShotAccessibilityTreeSearch algorithm. This is
// the default predicate used in FindElementType() and
// HandleAtomicLiveRegionChanged() below.
bool AllInterestingNodesPredicate(ui::BrowserAccessibility* start,
                                  ui::BrowserAccessibility* node) {
  BrowserAccessibilityAndroid* android_node =
      static_cast<BrowserAccessibilityAndroid*>(node);
  return android_node->IsInterestingOnAndroid();
}

bool AccessibilityNoOpPredicate(ui::BrowserAccessibility* start,
                                ui::BrowserAccessibility* node) {
  return true;
}

using SearchKeyData =
    std::tuple<SearchKeyToPredicateMap, PredicateToEnumMap, std::u16string>;

// Getter function for the search key to predicate map and all keys string.
const SearchKeyData& GetSearchKeyData() {
  static base::NoDestructor<SearchKeyData> search_key_data([] {
    // These are special unofficial strings sent from TalkBack/BrailleBack
    // to jump to certain categories of web elements.
    SearchKeyToPredicateMap search_key_to_predicate_map;
    PredicateToEnumMap predicate_to_enum_map;
    std::vector<std::u16string> all_search_keys;

    auto add_to_map = [&](std::u16string key,
                          ui::AccessibilityMatchPredicate predicate,
                          AccessibilityPredicateType type) {
      search_key_to_predicate_map[key] = std::move(predicate);
      predicate_to_enum_map[key] = type;
      all_search_keys.emplace_back(std::move(key));
    };

    add_to_map(u"ARTICLE", ui::AccessibilityArticlePredicate,
               AccessibilityPredicateType::kArticle);
    add_to_map(u"BLOCKQUOTE", ui::AccessibilityBlockquotePredicate,
               AccessibilityPredicateType::kBlockQuote);
    add_to_map(u"BUTTON", ui::AccessibilityButtonPredicate,
               AccessibilityPredicateType::kButton);
    add_to_map(u"CHECKBOX", ui::AccessibilityCheckboxPredicate,
               AccessibilityPredicateType::kCheckbox);
    add_to_map(u"COMBOBOX", ui::AccessibilityComboboxPredicate,
               AccessibilityPredicateType::kCombobox);
    add_to_map(u"CONTROL", ui::AccessibilityControlPredicate,
               AccessibilityPredicateType::kControl);
    add_to_map(u"FOCUSABLE", ui::AccessibilityFocusablePredicate,
               AccessibilityPredicateType::kFocusable);
    add_to_map(u"FRAME", ui::AccessibilityFramePredicate,
               AccessibilityPredicateType::kFrame);
    add_to_map(u"GRAPHIC", ui::AccessibilityGraphicPredicate,
               AccessibilityPredicateType::kGraphic);
    add_to_map(u"H1", ui::AccessibilityH1Predicate,
               AccessibilityPredicateType::kH1);
    add_to_map(u"H2", ui::AccessibilityH2Predicate,
               AccessibilityPredicateType::kH2);
    add_to_map(u"H3", ui::AccessibilityH3Predicate,
               AccessibilityPredicateType::kH3);
    add_to_map(u"H4", ui::AccessibilityH4Predicate,
               AccessibilityPredicateType::kH4);
    add_to_map(u"H5", ui::AccessibilityH5Predicate,
               AccessibilityPredicateType::kH5);
    add_to_map(u"H6", ui::AccessibilityH6Predicate,
               AccessibilityPredicateType::kH6);
    add_to_map(u"HEADING", ui::AccessibilityHeadingPredicate,
               AccessibilityPredicateType::kHeading);
    add_to_map(u"HEADING_SAME", ui::AccessibilityHeadingSameLevelPredicate,
               AccessibilityPredicateType::kHeadingSame);
    add_to_map(u"LANDMARK", ui::AccessibilityLandmarkPredicate,
               AccessibilityPredicateType::kLandmark);
    add_to_map(u"LINK", ui::AccessibilityLinkPredicate,
               AccessibilityPredicateType::kLink);
    add_to_map(u"LIST", ui::AccessibilityListPredicate,
               AccessibilityPredicateType::kList);
    add_to_map(u"LIST_ITEM", ui::AccessibilityListItemPredicate,
               AccessibilityPredicateType::kListItem);
    add_to_map(u"LIVE", ui::AccessibilityLiveRegionPredicate,
               AccessibilityPredicateType::kLive);
    add_to_map(u"MAIN", ui::AccessibilityMainPredicate,
               AccessibilityPredicateType::kMain);
    add_to_map(u"MEDIA", ui::AccessibilityMediaPredicate,
               AccessibilityPredicateType::kMedia);
    add_to_map(u"PARAGRAPH", ui::AccessibilityParagraphPredicate,
               AccessibilityPredicateType::kParagraph);
    add_to_map(u"RADIO", ui::AccessibilityRadioButtonPredicate,
               AccessibilityPredicateType::kRadio);
    add_to_map(u"RADIO_GROUP", ui::AccessibilityRadioGroupPredicate,
               AccessibilityPredicateType::kRadioGroup);
    add_to_map(u"SECTION", ui::AccessibilitySectionPredicate,
               AccessibilityPredicateType::kSection);
    add_to_map(u"TABLE", ui::AccessibilityTablePredicate,
               AccessibilityPredicateType::kTable);
    add_to_map(u"TEXT_FIELD", ui::AccessibilityTextfieldPredicate,
               AccessibilityPredicateType::kTextfield);
    add_to_map(u"TEXT_BOLD", ui::AccessibilityTextStyleBoldPredicate,
               AccessibilityPredicateType::kTextBold);
    add_to_map(u"TEXT_ITALIC", ui::AccessibilityTextStyleItalicPredicate,
               AccessibilityPredicateType::kTextItalic);
    add_to_map(u"TEXT_UNDER", ui::AccessibilityTextStyleUnderlinePredicate,
               AccessibilityPredicateType::kTextUnderline);
    add_to_map(u"TREE", ui::AccessibilityTreePredicate,
               AccessibilityPredicateType::kTree);
    add_to_map(u"UNVISITED_LINK", ui::AccessibilityUnvisitedLinkPredicate,
               AccessibilityPredicateType::kUnvisitedLink);
    add_to_map(u"VISITED_LINK", ui::AccessibilityVisitedLinkPredicate,
               AccessibilityPredicateType::kVisitedLink);

    // These are surfaced simply to document the html types, but do not do a
    // tree/predicate search.
    add_to_map(u"ROW", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kRow);
    add_to_map(u"ROW", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kRow);
    add_to_map(u"COLUMN", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kColumn);
    add_to_map(u"ROW_BOUNDS", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kRowBounds);
    add_to_map(u"COLUMN_BOUNDS", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kColumnBounds);
    add_to_map(u"TABLE_BOUNDS", AccessibilityNoOpPredicate,
               AccessibilityPredicateType::kTableBounds);

    // These do not have search predicates and are for metrics tracking.
    predicate_to_enum_map[u"UNKNOWN"] = AccessibilityPredicateType::kUnknown;
    predicate_to_enum_map[u"DEFAULT"] = AccessibilityPredicateType::kDefault;

    return std::make_tuple(std::move(search_key_to_predicate_map),
                           std::move(predicate_to_enum_map),
                           base::JoinString(std::move(all_search_keys), u","));
  }());

  return *search_key_data;
}

ui::AccessibilityMatchPredicate PredicateForSearchKey(
    std::u16string& element_type) {
  const auto& search_map =
      std::get<SearchKeyToPredicateMap>(GetSearchKeyData());
  auto it = search_map.find(element_type);
  if (it != search_map.end()) {
    return it->second;
  } else {
    element_type = u"UNKNOWN";
  }

  // If we don't recognize the selector, return any element that a
  // screen reader should navigate to.
  return AllInterestingNodesPredicate;
}

AccessibilityPredicateType EnumForPredicate(
    const std::u16string& element_type) {
  const auto& enum_map = std::get<PredicateToEnumMap>(GetSearchKeyData());
  auto it = enum_map.find(element_type);
  if (it != enum_map.end()) {
    return it->second;
  } else {
    NOTREACHED();
  }
}

// The element in the document for which we may be displaying an autofill popup.
int32_t g_element_hosting_autofill_popup_unique_id = ui::kInvalidAXNodeID;

// The element in the document that is the next element after
// |g_element_hosting_autofill_popup_unique_id|.
int32_t g_element_after_element_hosting_autofill_popup_unique_id =
    ui::kInvalidAXNodeID;

// Autofill popup will not be part of the |AXTree| that is sent by renderer.
// Hence, we need a proxy |AXNode| to represent the autofill popup.
ui::BrowserAccessibility* g_autofill_popup_proxy_node = nullptr;
ui::AXNode* g_autofill_popup_proxy_node_ax_node = nullptr;

void DeleteAutofillPopupProxy() {
  if (g_autofill_popup_proxy_node) {
    delete g_autofill_popup_proxy_node;
    delete g_autofill_popup_proxy_node_ax_node;
    g_autofill_popup_proxy_node = nullptr;
  }
}

// The most common use of the EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY
// API is to retrieve character bounds for one word at a time. There
// should never need to be a reason to return more than this many
// character bounding boxes at once. Set the limit much higher than needed
// but small enough to prevent wasting memory and cpu if abused.
const int kMaxCharacterBoundingBoxLen = 1024;

std::optional<int> MaybeFindRowColumn(ui::BrowserAccessibility* start_node,
                                      std::u16string element_type,
                                      bool forwards) {
  bool want_row = base::EqualsASCII(element_type, kHtmlTypeRow);
  bool want_col = base::EqualsASCII(element_type, kHtmlTypeColumn);
  bool want_row_bounds = base::EqualsASCII(element_type, kHtmlTypeRowBounds);
  bool want_col_bounds = base::EqualsASCII(element_type, kHtmlTypeColumnBounds);
  bool want_table_bounds =
      base::EqualsASCII(element_type, kHtmlTypeTableBounds);
  if (!want_row && !want_col && !want_row_bounds && !want_col_bounds &&
      !want_table_bounds) {
    // The search should continue for other types.
    return std::nullopt;
  }

  // See if we're in a table and grab the cell-like node we're under on the way.
  ui::BrowserAccessibility* table_node = start_node;
  ui::AXNode* cell_node = nullptr;
  int cur_row_index, cur_col_index;
  while (table_node) {
    if (AccessibilityTablePredicate(start_node, table_node)) {
      break;
    }

    auto* node = table_node->node();
    if (std::optional<int> row = node->GetTableCellDomRowIndex(),
        col = node->GetTableCellDomColIndex();
        row && col) {
      cell_node = node;
      cur_row_index = *row;
      cur_col_index = *col;
    }

    table_node = table_node->PlatformGetParent();
  }

  if (!table_node) {
    return ui::kInvalidAXNodeID;
  }

  ui::AXTree* tree = start_node->node()->tree();
  ui::AXTableInfo* table_info = tree->GetTableInfo(table_node->node());
  if (!table_info) {
    return ui::kInvalidAXNodeID;
  }

  // Nothing more to do if the table is empty.
  if (table_info->cell_ids.empty()) {
    return ui::kInvalidAXNodeID;
  }

  // This may occur if we're somewhere in the table but not within a cell e.g.
  // on the table node itself. In these cases, try to go to the first cell.
  if (!cell_node) {
    return table_info->cell_ids[0].empty() ? ui::kInvalidAXNodeID
                                           : table_info->cell_ids[0][0];
  }

  // Move in the desired direction by the element type.
  int want_row_index = cur_row_index, want_col_index = cur_col_index;
  if (want_row) {
    want_row_index +=
        forwards ? cell_node->GetTableCellDomRowSpan().value_or(1) : -1;
  }

  if (want_col) {
    want_col_index +=
        forwards ? cell_node->GetTableCellDomColSpan().value_or(1) : -1;
  }

  if (want_col_bounds || want_table_bounds) {
    want_row_index = forwards ? table_info->dom_row_count - 1 : 0;
  }

  if (want_row_bounds || want_table_bounds) {
    want_col_index = forwards ? table_info->dom_col_count - 1 : 0;
  }

  // This causes the caller to stop its search and indicate appropriately when
  // trying to move past a boundary.
  if (want_row_index < 0 ||
      static_cast<size_t>(want_row_index) >= table_info->dom_row_count ||
      want_col_index < 0 ||
      static_cast<size_t>(want_col_index) >= table_info->dom_col_count) {
    return ui::kInvalidAXNodeID;
  }

  // This causes the caller to stop its search and indicate appropriately when
  // trying to move to the same cell.
  if ((want_row_bounds && want_col_index == cur_col_index) ||
      (want_col_bounds && want_row_index == cur_row_index) ||
      (want_table_bounds && want_row_index == cur_row_index &&
       want_col_index == cur_col_index)) {
    return ui::kInvalidAXNodeID;
  }

  return table_info->cell_ids[want_row_index][want_col_index];
}

// Converts RangePairs into a pair of int vectors.
std::pair<std::vector<int>, std::vector<int>> ToVectorPair(
    const RangePairs& range_pairs) {
  std::vector<int> starts, ends;
  starts.reserve(range_pairs.size());
  ends.reserve(range_pairs.size());
  for (const auto& range : range_pairs) {
    starts.push_back(range.first);
    ends.push_back(range.second);
  }
  return {starts, ends};
}

template <class JMapKeyType,
          class CppKeyType,
          class CppConstructableType,
          class JavaType,
          class JniWrapperType>
ScopedJavaLocalRef<JMap<JMapKeyType, JArray<JArray<int32_t>>>> ToJavaRangesMap(
    JNIEnv* env,
    const std::optional<absl::flat_hash_map<CppKeyType, RangePairs>>&
        text_style_map,
    void (*SetJavaMapValue)(JNIEnv*,
                            jni_zero::JavaRef<jobject>,
                            JniWrapperType,
                            jni_zero::JavaRef<jintArray>,
                            jni_zero::JavaRef<jintArray>),
    base::RepeatingCallback<JavaType(CppConstructableType)> to_java_map_key,
    int* ranges_count) {
  if (!text_style_map) {
    return nullptr;
  }
  // The legacy `Java_*` helpers still erase the map to `jobject`, so
  // `JMapKeyType` must match `SetJavaMapValue`.
  ScopedJavaLocalRef<JMap<JMapKeyType, JArray<JArray<int32_t>>>> java_map =
      Java_AccessibilityNodeInfoUtils_createTextAttributeRangesMap(env);
  for (const auto& entry : *text_style_map) {
    JavaType java_map_key = to_java_map_key.Run(entry.first);
    std::pair<std::vector<int>, std::vector<int>> pair =
        ToVectorPair(entry.second);
    auto java_starts = ToJavaIntArray(env, pair.first);
    auto java_ends = ToJavaIntArray(env, pair.second);
    SetJavaMapValue(env, java_map, std::move(java_map_key), java_starts,
                    java_ends);
    if (ranges_count) {
      *ranges_count += entry.second.size();
    }
  }
  return java_map;
}

ScopedJavaLocalRef<JMap<JFloat, JArray<JArray<int32_t>>>> ToJavaFloatRangesMap(
    JNIEnv* env,
    const std::optional<absl::flat_hash_map<float, RangePairs>>& text_style_map,
    int* ranges_count) {
  return ToJavaRangesMap<JFloat>(
      env, text_style_map,
      &Java_AccessibilityNodeInfoUtils_setTextAttributeRangesMapFloatValue,
      base::BindRepeating(
          [](float value) { return static_cast<float>(value); }),
      ranges_count);
}

template <class T>
ScopedJavaLocalRef<JMap<JInteger, JArray<JArray<int32_t>>>> ToJavaIntRangesMap(
    JNIEnv* env,
    const std::optional<absl::flat_hash_map<T, RangePairs>>& text_style_map,
    int* ranges_count) {
  return ToJavaRangesMap<JInteger>(
      env, text_style_map,
      &Java_AccessibilityNodeInfoUtils_setTextAttributeRangesMapIntValue,
      base::BindRepeating([](T value) { return static_cast<int32_t>(value); }),
      ranges_count);
}

ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>>
ToJavaStringRangesMap(
    JNIEnv* env,
    const std::optional<absl::flat_hash_map<std::u16string, RangePairs>>&
        text_style_map,
    int* ranges_count) {
  return ToJavaRangesMap<jstring>(
      env, text_style_map,
      &Java_AccessibilityNodeInfoUtils_setTextAttributeRangesMapStringValue,
      base::BindRepeating(&base::android::ConvertUTF16ToJavaString,
                          base::Unretained(env)),
      ranges_count);
}

// If `node` is or is under an editable, returns the highest editable parent,
// otherwise returns null.
ui::AXNode* GetRootEditable(ui::AXNode* node) {
  while (node) {
    if (node->data().IsTextField()) {
      return node;
    }
    node = node->parent();
  }
  return node;
}

// Returns whether `position` complies with Blink's selection expectations:
// 1. In Blink (`WebAXObject::SetSelection`), selection offsets are
//    interpreted as text character offsets only when anchored to a text
//    object or an atomic text field; otherwise, offsets are interpreted as
//    child indices. Therefore, text positions must only be anchored to text
//    nodes or text fields.
// 2. `ConvertAndroidSelectionPositionToChrome` complies with this by
//    resolving text offsets on text-selectable nodes to their leaf text
//    descendants or text field anchors via `AsDomSelectionPosition()`, and
//    converting any text positions on non-text/non-textfield containers
//    (such as empty paragraphs or headings) to tree positions.
bool IsSelectionPositionValid(
    const ui::BrowserAccessibility::AXPosition& position) {
  if (position->IsTextPosition()) {
    if (!position->GetAnchor()->data().IsTextField() &&
        !position->GetAnchor()->IsText()) {
      DUMP_WILL_BE_NOTREACHED();
      return false;
    }
  }
  return true;
}

// These restrictions are primarily validated in `blink::AXSelection::IsValid()`
// for atomic text fields and in `blink::AssertUserSelection` in general, and
// are based on the behavior in `blink::SelectionAdjuster` class.
//
// Note: selections that span shadow DOM tree scopes are intentionally not
// rejected in this function. Unlike the other restrictions, Blink does not
// treat them as invalid and `SelectionAdjuster` shrinks them to a single tree
// scope (see `AdjustSelectionToAvoidCrossingShadowBoundaries`), and the
// adjusted selection is reported back through the selection changed event.
bool IsSelectionValid(
    const ui::BrowserAccessibility::AXPosition& start_position,
    const ui::BrowserAccessibility::AXPosition& end_position) {
  CHECK(!start_position->IsNullPosition());
  CHECK(!end_position->IsNullPosition());

  if (start_position->tree_id() != end_position->tree_id()) {
    return false;
  }

  if (start_position->GetAnchor() == end_position->GetAnchor()) {
    return true;
  }

  ui::AXNode* start_root_editable =
      GetRootEditable(start_position->GetAnchor());
  ui::AXNode* end_root_editable = GetRootEditable(end_position->GetAnchor());

  return start_root_editable == end_root_editable;
}

std::optional<ExtendedSelectionOffsetType> AsExtendedSelectionOffsetType(
    int32_t offset_type) {
  if (offset_type ==
          static_cast<int32_t>(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT) ||
      offset_type == static_cast<int32_t>(
                         ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD)) {
    return static_cast<ExtendedSelectionOffsetType>(offset_type);
  }
  return std::nullopt;
}

BrowserAccessibilityAndroid* GetDialogAncestor(
    BrowserAccessibilityAndroid* node) {
  ui::BrowserAccessibility* current = node;
  while (current) {
    BrowserAccessibilityAndroid* android_current =
        static_cast<BrowserAccessibilityAndroid*>(current);
    if (android_current->GetRole() == ax::mojom::Role::kDialog ||
        android_current->GetRole() == ax::mojom::Role::kAlertDialog) {
      return android_current;
    }
    current = current->PlatformGetParent();
  }
  return nullptr;
}

// Resolves an `AndroidPosition` to a text offset within `accessibility_focus`.
// Resolving succeeds if:
// - `pos` is a text offset on `accessibility_focus` itself, or
// - `pos` is a child offset at the start or end of `accessibility_focus`
//   (anchored on `accessibility_focus` or on its parent).
// Returns `ui::kAXAndroidUndefinedSelectionIndex` otherwise.
int ResolvePositionToTextOffsetForNode(
    const BrowserAccessibilityManagerAndroid::AndroidPosition& pos,
    BrowserAccessibilityAndroid* accessibility_focus) {
  if (!pos.node || !accessibility_focus) {
    return ui::kAXAndroidUndefinedSelectionIndex;
  }

  // Text offset on `accessibility_focus` itself.
  if (pos.offset_type == ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT) {
    if (pos.node == accessibility_focus) {
      return pos.offset;
    }
    return ui::kAXAndroidUndefinedSelectionIndex;
  }

  CHECK_EQ(pos.offset_type, ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);

  // Child-offset boundaries on the parent of `accessibility_focus`.
  if (accessibility_focus->PlatformGetParent() == pos.node) {
    std::optional<size_t> index_in_parent =
        accessibility_focus->GetIndexInParent();
    // TODO(crbug.com/564162661): Consider converting this to a CHECK.
    if (!index_in_parent.has_value()) {
      DUMP_WILL_BE_NOTREACHED();
      return ui::kAXAndroidUndefinedSelectionIndex;
    }
    // Beginning of the node's text content.
    if (static_cast<size_t>(pos.offset) == *index_in_parent) {
      return 0;
    }
    // End of the node's text content (boundary before next sibling).
    if (static_cast<size_t>(pos.offset) == *index_in_parent + 1) {
      return static_cast<int>(
          accessibility_focus->GetTextContentUTF16().length());
    }
  }

  // Child-offset boundaries on `accessibility_focus` itself.
  if (pos.node == accessibility_focus) {
    if (pos.offset == 0) {
      return 0;
    }
    if (static_cast<size_t>(pos.offset) == pos.node->PlatformChildCount()) {
      return static_cast<int>(
          accessibility_focus->GetTextContentUTF16().length());
    }
  }

  return ui::kAXAndroidUndefinedSelectionIndex;
}

}  // anonymous namespace

class WebContentsAccessibilityBase::Connector
    : public RenderWidgetHostConnector {
 public:
  Connector(WebContents* web_contents,
            WebContentsAccessibilityBase* accessibility);
  ~Connector() override = default;

  void DeleteEarly();

  // RenderWidgetHostConnector:
  void UpdateRenderProcessConnection(
      RenderWidgetHostViewAndroid* old_rwhva,
      RenderWidgetHostViewAndroid* new_rhwva) override;

 private:
  std::unique_ptr<WebContentsAccessibilityBase> accessibility_;
};

WebContentsAccessibilityBase::Connector::Connector(
    WebContents* web_contents,
    WebContentsAccessibilityBase* accessibility)
    : RenderWidgetHostConnector(web_contents), accessibility_(accessibility) {
  Initialize();
}

void WebContentsAccessibilityBase::Connector::DeleteEarly() {
  RenderWidgetHostConnector::DestroyEarly();
}

void WebContentsAccessibilityBase::Connector::UpdateRenderProcessConnection(
    RenderWidgetHostViewAndroid* old_rwhva,
    RenderWidgetHostViewAndroid* new_rwhva) {
  if (old_rwhva) {
    old_rwhva->SetWebContentsAccessibility(nullptr);
  }
  if (new_rwhva) {
    new_rwhva->SetWebContentsAccessibility(accessibility_.get());
  }
  accessibility_->UpdateBrowserAccessibilityManager();
}

WebContentsAccessibilityBase::WebContentsAccessibilityBase(
    WebContents* web_contents)
    : WebContentsObserver(web_contents),
      web_contents_(static_cast<WebContentsImpl*>(web_contents)),
      frame_info_initialized_(false),
      max_content_changed_events_to_fire_(GetMaxContentChangedEventsToFire()) {
  // We must initialize this after weak_ptr_factory_ because it can result in
  // calling UpdateBrowserAccessibilityManager() which accesses
  // weak_ptr_factory_.
  connector_ = new Connector(web_contents, this);
}

WebContentsAccessibilityBase::WebContentsAccessibilityBase(
    const ui::AXTreeUpdate* ax_tree_snapshot)
    : web_contents_(nullptr), frame_info_initialized_(false) {
  CHECK(ax_tree_snapshot);
  snapshot_root_manager_ = std::make_unique<BrowserAccessibilityManagerAndroid>(
      *ax_tree_snapshot, GetWeakPtr(), *this, nullptr);
  snapshot_root_manager_->BuildAXTreeHitTestCache();
  connector_ = nullptr;
}

WebContentsAccessibilityBase::~WebContentsAccessibilityBase() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  // Clean up autofill popup proxy node in case the popup was not dismissed.
  DeleteAutofillPopupProxy();

  Java_WebContentsAccessibilityImpl_onNativeObjectDestroyed(env, obj);
}

void WebContentsAccessibilityBase::InnerWebContentsAttached(
    WebContents* inner_web_contents,
    RenderFrameHost* render_frame_host) {
  if (!scoped_accessibility_mode_) {
    return;
  }
  BrowserAccessibilityStateImpl* accessibility_state =
      BrowserAccessibilityStateImpl::GetInstance();
  for (WebContentsImpl* wc : static_cast<WebContentsImpl*>(inner_web_contents)
                                 ->GetWebContentsAndAllInner()) {
    if (!wc->IsBeingDestroyed() && !wc->IsNeverComposited()) {
      inner_scoped_accessibility_modes_.push_back(
          accessibility_state->CreateScopedModeForWebContents(
              wc, scoped_accessibility_mode_->mode()));
    }
  }
}

ScopedJavaLocalRef<JWebContentsAccessibilityImpl>
WebContentsAccessibilityBase::GetJavaObject(JNIEnv* env) const {
  return Java_WebContentsAccessibilityImpl_get(
      env, reinterpret_cast<intptr_t>(this));
}

ui::AXPlatformNodeId WebContentsAccessibilityBase::GetOrCreateAXNodeUniqueId(
    ui::AXNodeID ax_node_id) {
  auto [iter, inserted] =
      ax_unique_ids_.try_emplace(ax_node_id, ui::AXUniqueId::CreateInvalid());
  if (inserted) {
    iter->second = ui::AXUniqueId::Create();
  }
  return iter->second;
}

void WebContentsAccessibilityBase::OnAXNodeDeleted(ui::AXNodeID ax_node_id) {
  ax_unique_ids_.erase(ax_node_id);
}

void WebContentsAccessibilityBase::ConnectInstanceToRootManager(JNIEnv* env) {
  BrowserAccessibilityManagerAndroid* manager =
      GetRootBrowserAccessibilityManager();

  if (manager) {
    manager->set_web_contents_accessibility(GetWeakPtr());
  }
}

void WebContentsAccessibilityBase::UpdateBrowserAccessibilityManager() {
  // Cross-RFH swaps without `HandleNavigate()` (such as BFCache restore or
  // prerender activation) change the active root manager, so drop stale tooltip
  // tracking from the previous page.
  OnTooltipCleared();
  BrowserAccessibilityManagerAndroid* manager =
      GetRootBrowserAccessibilityManager();
  if (manager) {
    manager->set_web_contents_accessibility(GetWeakPtr());
  }
}

void WebContentsAccessibilityBase::DeleteEarly(JNIEnv* env) {
  if (connector_) {
    connector_->DeleteEarly();
  } else {
    delete this;
  }
}

void WebContentsAccessibilityBase::DisableRendererAccessibility(JNIEnv* env) {
  // This method should only be called when |snapshot_root_manager_| is null,
  // which means this instance was constructed via a web contents and not an
  // AXTreeUpdate (e.g. for snapshots, frozen tabs, paint preview, etc).
  CHECK(!snapshot_root_manager_, base::NotFatalUntil::M159);

  // To disable the renderer, the root manager /should/ already be connected to
  // this instance, and we need to reset the weak pointer it has to |this|. In
  // some rare cases, such as if a user rapidly toggles accessibility on/off,
  // a manager may not be connected, in which case a reset is not needed.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (root_manager) {
    root_manager->ResetWebContentsAccessibility();
  }

  // The local cache of Java strings can be cleared, and we should reset any
  // local state variables. The Connector should continue to live, since we want
  // the RFHI to still have access to this object for possible re-enables,
  // or frame notifications.
  common_string_cache_.clear();
  ResetContentChangedEventsCounter();
  OnTooltipCleared();

  // Turn off accessibility on the renderer side by resetting the AXMode.
  scoped_accessibility_mode_.reset();
  inner_scoped_accessibility_modes_.clear();
}

void WebContentsAccessibilityBase::ReEnableRendererAccessibility(
    JNIEnv* env,
    JavaRef<JWebContents> jweb_contents) {
  // This method should only be called when |snapshot_root_manager_| is null,
  // which means this instance was constructed via a web contents and not an
  // AXTreeUpdate (e.g. for snapshots, frozen tabs, paint preview, etc).
  CHECK(!snapshot_root_manager_, base::NotFatalUntil::M159);

  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);
  CHECK(web_contents, base::NotFatalUntil::M159);

  // A request to re-enable renderer accessibility implies AT use on the
  // Java-side, so we need to set the root manager's reference to |this| to
  // rebuild the C++ -> Java bridge. The web contents may have changed, so
  // update the reference just in case.
  web_contents_ = static_cast<WebContentsImpl*>(web_contents);
  Observe(web_contents_);

  // If we are re-enabling, the root manager may already be connected, in which
  // case we can set its weak pointer to |this|. However, if a user has rapidly
  // turned accessibility on/off, the manager may not be ready. If the manager
  // is not ready, the framework will continue polling until it is connected.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (root_manager) {
    root_manager->set_web_contents_accessibility(GetWeakPtr());
  }
}

void WebContentsAccessibilityBase::SetBrowserAXMode(
    JNIEnv* env,
    bool is_known_screen_reader_enabled,
    bool is_complex_accessibility_service_enabled,
    bool is_form_controls_candidate,
    bool is_on_screen_mode_candidate,
    bool is_any_accessibility_service_enabled,
    bool is_auto_disable_candidate) {
  // Set the AXMode based on currently running services, sent from Java-side
  // code. If neither an accessibility service nor a password manager is
  // enabled, do not enable an AXMode (disabling an existing AXMode is left to
  // AutoDisableAccessibilityHandler). Otherwise, set the AXMode in the
  // following priority:
  //
  // (Note: This must /always/ take the top priority when an AXMode is set.)
  // 1. If the performance filtering enterprise policy is disabled, then the
  // mode must be the most complete mode possible (i.e. no performance
  // optimizations). (ui::kAXModeComplete | ui::AXMode::kScreenReader)
  //
  // 2. When a known screen reader is running, use
  // ui::kAXModeComplete | ui::AXMode::kAXModeScreenReader.
  //     2a. (Experimental) If a known screen reader is the only service
  //     running, then this is a candidate to use the "on screen only"
  //     experimental mode. (ui::kAXModeOnScreen | ui::kAXModeScreenReader)
  //
  // 3. When services are running that require detailed information according to
  // the Java-side code (i.e. a "complex" accessibility service), use the
  // complete mode. (ui::kAXModeComplete)
  //
  // 4. When the only services running are password managers, then this is a
  // candidate for filtering for only form controls. (ui::kAXModeFormControls)
  //
  // 5. As a final case - at least one accessibility service must be enabled,
  // and the union of all services has not requested enough information to be in
  // a complete state, but has requested more than a limited state such as form
  // controls, so fallback to a basic state. (ui::kAXModeBasic)
  BrowserAccessibilityStateImpl* accessibility_state =
      BrowserAccessibilityStateImpl::GetInstance();
  if (!accessibility_state->IsAXModeChangeAllowed() ||
      !accessibility_state->IsActivationFromPlatformEnabled()) {
    scoped_accessibility_mode_.reset();
    inner_scoped_accessibility_modes_.clear();
    return;
  }
  // Without accessibility services or password managers, do not enable an
  // AXMode on auto-disable candidates. Do not turn it off immediately, this is
  // left to AutoDisableAccessibilityHandler.
  if (is_auto_disable_candidate && !is_form_controls_candidate &&
      !is_any_accessibility_service_enabled) {
    return;
  }
  ui::AXMode target_mode;
  if (!accessibility_state->IsPerformanceFilteringAllowed()) {
    // Adds kScreenReader to ensure no filtering via the non-screen-reader case.
    target_mode = ui::kAXModeComplete | ui::AXMode::kScreenReader;
  } else if (is_known_screen_reader_enabled) {
    target_mode = ui::kAXModeComplete | ui::AXMode::kScreenReader;
    if (is_on_screen_mode_candidate &&
        features::IsAccessibilityOnScreenAXModeEnabled()) {
      target_mode = ui::kAXModeOnScreen | ui::AXMode::kScreenReader;
    }
  } else if (is_complex_accessibility_service_enabled) {
    target_mode = ui::kAXModeComplete;
  } else if (is_form_controls_candidate) {
    target_mode = ui::kAXModeFormControls;
  } else {
    target_mode = ui::kAXModeBasic;
  }

  // Scope `target_mode` strictly to `web_contents_` and any attached inner
  // WebContents (such as GuestView / SlimWebViewGuest, which do not have their
  // own Java WebContentsAccessibilityImpl and delegate to the outer instance).
  // `web_contents_` is null for Paint Preview snapshot instances.
  if (web_contents_) {
    scoped_accessibility_mode_ =
        accessibility_state->CreateScopedModeForWebContents(web_contents_,
                                                            target_mode);
    std::vector<std::unique_ptr<ScopedAccessibilityMode>> new_inner_modes;
    for (WebContentsImpl* wc : web_contents_->GetWebContentsAndAllInner()) {
      if (wc != web_contents_ && !wc->IsBeingDestroyed() &&
          !wc->IsNeverComposited()) {
        new_inner_modes.push_back(
            accessibility_state->CreateScopedModeForWebContents(wc,
                                                                target_mode));
      }
    }
    inner_scoped_accessibility_modes_ = std::move(new_inner_modes);
  } else {
    scoped_accessibility_mode_.reset();
    inner_scoped_accessibility_modes_.clear();
  }
}

bool WebContentsAccessibilityBase::IsRootManagerConnected(JNIEnv* env) {
  return !!GetRootBrowserAccessibilityManager();
}

bool WebContentsAccessibilityBase::IsAXModeChangeAllowed(JNIEnv* env) {
  return BrowserAccessibilityStateImpl::GetInstance()->IsAXModeChangeAllowed();
}

void WebContentsAccessibilityBase::SetAllowImageDescriptions(
    JNIEnv* env,
    bool allow_image_descriptions) {
  allow_image_descriptions_ = allow_image_descriptions;
}

BrowserAccessibilityAndroid*
WebContentsAccessibilityBase::GetAccessibilityFocus() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return nullptr;
  }
  int32_t id =
      Java_WebContentsAccessibilityImpl_getAccessibilityFocusId(env, obj);
  return GetAXFromUniqueID(id);
}

void WebContentsAccessibilityBase::HandleContentChanged(
    int32_t unique_id,
    bool set_subtree_changed) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  // If there are a large number of changes it's too expensive to fire all of
  // them, so we just fire one on the root instead.
  content_changed_events_++;
  if (content_changed_events_ < max_content_changed_events_to_fire_) {
    // If it's less than the max event count, fire the event on the specific
    // node that changed.
    Java_WebContentsAccessibilityImpl_handleContentChanged(env, obj, unique_id,
                                                           set_subtree_changed);
  } else if (content_changed_events_ == max_content_changed_events_to_fire_) {
    // If it's equal to the max event count, fire the event on the
    // root instead.
    BrowserAccessibilityManagerAndroid* root_manager =
        GetRootBrowserAccessibilityManager();
    if (root_manager) {
      auto* root_node = static_cast<BrowserAccessibilityAndroid*>(
          root_manager->GetBrowserAccessibilityRoot());
      if (root_node) {
        Java_WebContentsAccessibilityImpl_handleContentChanged(
            env, obj, root_node->GetUniqueId(), /* set_subtree_changed */ true);
      }
    }
  }
}

void WebContentsAccessibilityBase::HandleFocusChanged(
    int32_t unique_id,
    bool is_root_or_frame_root) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleFocusChanged(env, obj, unique_id,
                                                       is_root_or_frame_root);
}

void WebContentsAccessibilityBase::HandleCheckStateChanged(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleCheckStateChanged(env, obj,
                                                            unique_id);
}

void WebContentsAccessibilityBase::HandleClicked(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleClicked(env, obj, unique_id);
}

void WebContentsAccessibilityBase::HandleMenuOpened(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleMenuOpened(env, obj, unique_id);
}

void WebContentsAccessibilityBase::HandleWindowContentChange(int32_t unique_id,
                                                             int32_t subType) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleWindowContentChange(
      env, obj, unique_id, subType);
}

void WebContentsAccessibilityBase::HandleScrollPositionChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleScrollPositionChanged(env, obj,
                                                                unique_id);
}

void WebContentsAccessibilityBase::HandleSortDirectionChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleSortDirectionChanged(env, obj,
                                                               unique_id);
}

void WebContentsAccessibilityBase::HandleScrolledToAnchor(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleMoveAccessibilityFocus(env, obj,
                                                                 unique_id);
}

void WebContentsAccessibilityBase::HandleDialogPaneOpened(int32_t unique_id) {
  // Skip firing `HandlePaneOpened()` when this dialog is already active or was
  // already announced as the most recently opened dialog.
  if (unique_id == active_dialog_unique_id_ ||
      unique_id == last_opened_dialog_unique_id_) {
    return;
  }
  last_opened_dialog_unique_id_ = unique_id;
  HandlePaneOpened(unique_id);
}

void WebContentsAccessibilityBase::ClearLastOpenedDialog(int32_t unique_id) {
  if (last_opened_dialog_unique_id_ == unique_id) {
    last_opened_dialog_unique_id_ = ui::kAXAndroidInvalidViewId;
  }
}

void WebContentsAccessibilityBase::HandlePaneOpened(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handlePaneOpened(env, obj, unique_id);
}

void WebContentsAccessibilityBase::HandlePaneClosed(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handlePaneClosed(env, obj, unique_id);
}

void WebContentsAccessibilityBase::HandleAtomicLiveRegionChanged(
    BrowserAccessibilityAndroid& android_root_node) {
  bool root_has_nonempty_name =
      !android_root_node.GetString16Attribute(ax::mojom::StringAttribute::kName)
           .empty();

  // TODO(crbug.com/478972594): this condition isn't technically part of
  // accessible name computation. It should only be valid to do this for roles
  // that support `ui::SupportsNamingFromChildContents`. This condition makes it
  // so that we rarely if ever traverse into descendants.
  bool root_has_nonempty_text =
      !android_root_node.GetTextContentUTF16().empty();

  // If our root node is a leaf, is "interesting", and has an accessible name
  // which can be announced, simply fire a node changed event for our current
  // node and return early.
  if (android_root_node.IsLeaf() &&
      android_root_node.IsInterestingOnAndroid() &&
      (root_has_nonempty_name || root_has_nonempty_text)) {
    return HandleLiveRegionNodeChanged(android_root_node.GetUniqueId());
  }

  // Begin iterating over the atomic subtree, jumping to the next interesting
  // element while we are still inside of our atomic live region rooted at
  // `android_root_node`.
  BrowserAccessibilityAndroid* current_node = &android_root_node;
  while (current_node) {
    // If node has an accessible name which can be announced, fire a node
    // changed event.
    if (!current_node->GetString16Attribute(ax::mojom::StringAttribute::kName)
             .empty() ||
        // TODO(crbug.com/478972594), similarly to the root, this shouldn't be
        // part of name computation generally.
        !current_node->GetTextContentUTF16().empty()) {
      HandleLiveRegionNodeChanged(current_node->GetUniqueId());
    }

    // Now, let's jump to the next interesting element using
    // OneShotAccessibilityTreeSearch. We pass in the `scope_node` to the
    // constructor. When going forwards, we search all of the nodes in the
    // subtree rooted at `scope_node`.
    ui::OneShotAccessibilityTreeSearch tree_search(&android_root_node);
    // The first potential match from the predicate will be the one immediate
    // following the start node.
    tree_search.SetStartNode(current_node);
    // We want to search the tree as if we were swiping to the next element.
    tree_search.SetDirection(ui::OneShotAccessibilityTreeSearch::FORWARDS);
    // Only select the next interesting node.
    tree_search.SetResultLimit(1);
    // We want to search the entire subtree, but stop once we exit scope.
    tree_search.SetImmediateDescendantsOnly(false);
    tree_search.SetCanWrapToLastElement(false);
    tree_search.SetOnscreenOnly(false);
    // Only interesting nodes are considered to be a match.
    tree_search.AddPredicate(std::move(AllInterestingNodesPredicate));

    // If we cannot find another node in our live region, stop the search.
    if (tree_search.CountMatches() == 0) {
      break;
    }
    // Otherwise, set out `current_node` marker to the next interesting node
    // we found in the subtree.
    current_node = static_cast<BrowserAccessibilityAndroid*>(
        tree_search.GetMatchAtIndex(0));
  }
}

void WebContentsAccessibilityBase::HandleLiveRegionNodeChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleLiveRegionNodeChanged(env, obj,
                                                                unique_id);
}

void WebContentsAccessibilityBase::HandleDefaultActionVerbChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleDefaultActionVerbChanged(env, obj,
                                                                   unique_id);
}

void WebContentsAccessibilityBase::HandleTextSelectionChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleTextSelectionChanged(env, obj,
                                                               unique_id);
}

void WebContentsAccessibilityBase::HandleEditableTextChanged(int32_t unique_id,
                                                             int32_t subType) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleEditableTextChanged(
      env, obj, unique_id, subType);
}

void WebContentsAccessibilityBase::HandleSpinButtonStepIntent(
    int32_t unique_id) {
  should_announce_full_text_ = true;
  HandleEditableTextChanged(
      unique_id, ANDROID_ACCESSIBILITY_EVENT_TEXT_CHANGE_TYPE_UNDEFINED);
  should_announce_full_text_ = false;
}

void WebContentsAccessibilityBase::HandleActiveDescendantChanged(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleMoveAccessibilityFocus(env, obj,
                                                                 unique_id);
}

void WebContentsAccessibilityBase::SignalEndOfTestForTesting(JNIEnv* env) {
  ui::BrowserAccessibilityManager* manager =
      web_contents_->GetRootBrowserAccessibilityManager();
  manager->SignalEndOfTest();
}

bool WebContentsAccessibilityBase::HasScopedAXModeForTesting(JNIEnv* env) {
  return scoped_accessibility_mode_ != nullptr;
}

bool WebContentsAccessibilityBase::AreAllChildTreesLoadedForTesting(
    JNIEnv* env) {
  if (!web_contents_ || web_contents_->IsLoading()) {
    return false;
  }
  BrowserAccessibilityManagerAndroid* manager =
      GetRootBrowserAccessibilityManager();
  if (!manager || !manager->GetTreeData().loaded) {
    return false;
  }
  ui::BrowserAccessibility* root = manager->GetBrowserAccessibilityRoot();
  if (!root || !root->node()) {
    return false;
  }
  // Map each active frame's `ui::BrowserAccessibilityManager` to its
  // `FrameTreeNode` so `AreAllChildTreesLoaded()` rejects stale trees from
  // pending-delete `RenderFrameHost`s and verifies attached child trees against
  // their committed URLs (mirroring
  // `DumpAccessibilityTestBase::WaitForAllFramesLoaded()`). That prevents
  // same-process frames reusing a `RenderFrameHost` from matching an initial
  // `about:blank` tree with `loaded == true`, without requiring unattached or
  // render-throttled frames to have loaded accessibility managers.
  absl::flat_hash_map<const ui::AXTreeManager*, const FrameTreeNode*>
      current_frame_nodes;
  for (FrameTreeNode* frame_node :
       web_contents_->GetPrimaryFrameTree().Nodes()) {
    if (ui::BrowserAccessibilityManager* frame_manager =
            frame_node->current_frame_host()->browser_accessibility_manager()) {
      current_frame_nodes.emplace(frame_manager, frame_node);
    }
  }
  return AreAllChildTreesLoaded(*root->node(), current_frame_nodes);
}

void WebContentsAccessibilityBase::HandleEndOfTestSignal() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_handleEndOfTestSignal(env, obj);
}

void WebContentsAccessibilityBase::HandleSliderChanged(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleSliderChanged(env, obj, unique_id);
}

void WebContentsAccessibilityBase::SendDelayedWindowContentChangedEvent() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_sendDelayedWindowContentChangedEvent(env,
                                                                         obj);
}

void WebContentsAccessibilityBase::HandleHover(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleHover(env, obj, unique_id);
}

bool WebContentsAccessibilityBase::OnHoverEvent(
    const ui::MotionEventAndroid& event) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return false;
  }

  if (!Java_WebContentsAccessibilityImpl_onHoverEvent(
          env, obj,
          ui::MotionEventAndroid::GetAndroidAction(event.GetAction()))) {
    return false;
  }

  // |HitTest| sends an IPC to the render process to do the hit testing.
  // The response is handled by HandleHover when it returns.
  // Hover event was consumed by accessibility by now. Return true to
  // stop the event from proceeding.
  if (event.GetAction() != ui::MotionEvent::Action::HOVER_EXIT &&
      GetRootBrowserAccessibilityManager()) {
    gfx::PointF point = event.GetPointPix();
    point.Scale(1 / page_scale_);
    GetRootBrowserAccessibilityManager()->HitTest(gfx::ToFlooredPoint(point),
                                                  /*request_id=*/0);
  }

  return true;
}

bool WebContentsAccessibilityBase::OnHoverEventNoRenderer(JNIEnv* env,
                                                          float x,
                                                          float y) {
  gfx::PointF point = gfx::PointF(x, y);
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager()) {
    auto* hover_node = static_cast<BrowserAccessibilityAndroid*>(
        root_manager->ApproximateHitTest(gfx::ToFlooredPoint(point)));
    if (hover_node &&
        hover_node != root_manager->GetBrowserAccessibilityRoot()) {
      HandleHover(hover_node->GetUniqueId());
      return true;
    }
  }
  return false;
}

void WebContentsAccessibilityBase::HandleNavigate(int32_t root_id) {
  active_dialog_unique_id_ = ui::kAXAndroidInvalidViewId;
  last_opened_dialog_unique_id_ = ui::kAXAndroidInvalidViewId;
  OnTooltipCleared();
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleNavigate(env, obj, root_id);
}

void WebContentsAccessibilityBase::HandleInitialLoadComplete(int32_t root_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }
  Java_WebContentsAccessibilityImpl_handleInitialLoadComplete(env, obj,
                                                              root_id);
}

void WebContentsAccessibilityBase::UpdateMaxNodesInCache() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_updateMaxNodesInCache(env, obj);
}

void WebContentsAccessibilityBase::ClearNodeInfoCacheForGivenId(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_clearNodeInfoCacheForGivenId(env, obj,
                                                                 unique_id);
}

// TODO(crbug.com/485227837): Remove experiment's methods
void WebContentsAccessibilityBase::ValidateA11yCacheForExperiment() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> wcai_obj =
      GetJavaObject(env);
  if (wcai_obj.is_null()) {
    return;
  }
  ScopedJavaLocalRef<JFakeAndroidCache> obj =
      Java_WebContentsAccessibilityImpl_getFakeAndroidCache(env, wcai_obj);
  if (obj.is_null()) {
    return;
  }

  Java_FakeAndroidCache_validateAccessibilityForExperiment(env, obj);
}

std::u16string
WebContentsAccessibilityBase::GenerateAccessibilityNodeInfoString(
    int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return {};
  }

  return base::android::ConvertJavaStringToUTF16(
      Java_WebContentsAccessibilityImpl_generateAccessibilityNodeInfoString(
          env, obj, unique_id));
}

ScopedJavaLocalRef<jstring>
WebContentsAccessibilityBase::GetSupportedHtmlElementTypes(JNIEnv* env) {
  const std::u16string& all_keys = std::get<std::u16string>(GetSearchKeyData());
  return GetCanonicalJNIString(env, all_keys).AsLocalRef(env);
}

WebContentsAccessibilityBase::WebContentsAccessibilityBase() = default;

int32_t WebContentsAccessibilityBase::GetRootId(JNIEnv* env) {
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager()) {
    auto* root = static_cast<BrowserAccessibilityAndroid*>(
        root_manager->GetBrowserAccessibilityRoot());
    if (root) {
      return static_cast<int32_t>(root->GetUniqueId());
    }
  }
  return ui::kAXAndroidInvalidViewId;
}

bool WebContentsAccessibilityBase::IsNodeValid(JNIEnv* env, int32_t unique_id) {
  return GetAXFromUniqueID(unique_id) != nullptr;
}

void WebContentsAccessibilityBase::HitTest(JNIEnv* env, int32_t x, int32_t y) {
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager()) {
    root_manager->HitTest(gfx::Point(x, y), /*request_id=*/0);
  }
}

bool WebContentsAccessibilityBase::IsEditableText(JNIEnv* env,
                                                  int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->IsTextField();
}

bool WebContentsAccessibilityBase::IsFocused(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->IsFocused();
}

bool WebContentsAccessibilityBase::IsTextSelectable(JNIEnv* env,
                                                    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->IsTextSelectable();
}

gfx::Rect WebContentsAccessibilityBase::GetAbsoluteBoundsForNode(
    BrowserAccessibilityAndroid* node,
    ui::AXOffscreenResult* offscreen_result) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager || !node) {
    return gfx::Rect();
  }

  float dip_scale = 1 / root_manager->device_scale_factor();
  return gfx::ScaleToEnclosingRect(
      node->GetUnclippedRootFrameBoundsRect(offscreen_result), dip_scale,
      dip_scale);
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetAbsolutePositionForNode(JNIEnv* env,
                                                         int32_t unique_id) {
  if (!GetRootBrowserAccessibilityManager()) {
    return nullptr;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return nullptr;
  }

  gfx::Rect absolute_rect = GetAbsoluteBoundsForNode(node);
  int rect[] = {absolute_rect.x(), absolute_rect.y(), absolute_rect.right(),
                absolute_rect.bottom()};
  return ToJavaIntArray(env, rect);
}

static size_t ActualUnignoredChildCount(const ui::AXNode* node) {
  size_t count = 0;
  for (const ui::AXNode* child : node->children()) {
    if (child->IsIgnored()) {
      count += ActualUnignoredChildCount(child);
    } else {
      ++count;
    }
  }
  return count;
}

void WebContentsAccessibilityBase::UpdateAccessibilityNodeInfoBoundsRect(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    int32_t unique_id,
    BrowserAccessibilityAndroid* node) {
  if (!GetRootBrowserAccessibilityManager()) {
    return;
  }

  ui::AXOffscreenResult offscreen_result = ui::AXOffscreenResult::kOnscreen;
  gfx::Rect absolute_rect = GetAbsoluteBoundsForNode(node, &offscreen_result);
  gfx::Rect parent_relative_rect = absolute_rect;
  if (auto* parent = static_cast<BrowserAccessibilityAndroid*>(
          node->PlatformGetParent())) {
    gfx::Rect parent_rect = GetAbsoluteBoundsForNode(parent);
    parent_relative_rect.Offset(-parent_rect.OffsetFromOrigin());
  }
  bool is_offscreen = offscreen_result == ui::AXOffscreenResult::kOffscreen;

  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoLocation(
      env, obj, info, unique_id, absolute_rect.x(), absolute_rect.y(),
      parent_relative_rect.x(), parent_relative_rect.y(), absolute_rect.width(),
      absolute_rect.height(), is_offscreen);
}

bool WebContentsAccessibilityBase::UpdateCachedAccessibilityNodeInfo(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    int32_t unique_id) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return false;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node || node->IsIgnored()) {
    return false;
  }

  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> wcai_obj =
      GetJavaObject(env);
  if (wcai_obj.is_null()) {
    return false;
  }
  ScopedJavaLocalRef<JAccessibilityNodeInfoBuilder> obj =
      Java_WebContentsAccessibilityImpl_getAccessibilityNodeInfoBuilder(
          env, wcai_obj);
  if (obj.is_null()) {
    return false;
  }

  // Update cached nodes by providing new enclosing Rects
  UpdateAccessibilityNodeInfoBoundsRect(env, obj, info, unique_id, node);

  return true;
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoChildIds(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  // Build a vector of child ids
  std::vector<int> child_ids;
  for (const auto& child : node->PlatformChildren()) {
    const auto& android_node =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    child_ids.push_back(android_node.GetUniqueId());
  }
  if (child_ids.size()) {
    Java_AccessibilityNodeInfoBuilder_addAccessibilityNodeInfoChildren(
        env, obj, info, ToJavaIntArray(env, child_ids));
  }
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoBooleanAttributes(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  int32_t unique_id = node->GetUniqueId();
  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoBooleanAttributes(
      env, obj, info, unique_id, node->IsCheckable(), node->IsClickable(),
      node->IsContentInvalid(), node->IsEnabled(), node->IsEditable(),
      node->IsFocusable(), node->IsFocused(), node->HasImage(),
      node->IsPasswordField(), node->IsScrollable(), node->IsSelected(),
      node->IsTextSelectable(), node->IsVisibleToUser(),
      node->HasCharacterLocations(), node->IsRequired(),
      node->IsHeading() || node->IsTableHeader(), node->HasLayoutBasedActions(),
      !node->GetTextContentUTF16().empty());
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoActionAttributes(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  int32_t unique_id = node->GetUniqueId();
  Java_AccessibilityNodeInfoBuilder_addAccessibilityNodeInfoActions(
      env, obj, info, unique_id, node->CanScrollForward(),
      node->CanScrollBackward(), node->CanScrollUp(), node->CanScrollDown(),
      node->CanScrollLeft(), node->CanScrollRight(), node->IsClickable(),
      node->IsTextField(), node->IsEnabled(), node->IsEditable(),
      node->IsFocusable(), node->IsFocused(), node->IsCollapsed(),
      node->IsExpanded(), node->HasNonEmptyValue(),
      !node->GetTextContentUTF16().empty(), node->IsSeekControl(),
      node->IsFormDescendant(), !node->GetAndroidTooltipText().empty(),
      tooltip_showing_unique_id_ == unique_id);
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoBaseAttributes(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node,
    int parent_id) {
  CHECK(!obj.is_null());

  int32_t unique_id = node->GetUniqueId();
  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoBaseAttributes(
      env, obj, info, unique_id, parent_id,
      GetCanonicalJNIString(env, node->GetClassName()),
      GetCanonicalJNIString(env, node->GetRoleString()),
      GetCanonicalJNIString(env, node->GetAndroidRoleDescription()),
      base::android::ConvertUTF16ToJavaString(env, node->GetAndroidHint()),
      base::android::ConvertUTF16ToJavaString(env,
                                              node->GetAndroidTooltipText()),
      base::android::ConvertUTF16ToJavaString(env, node->GetTargetUrl()),
      node->CanOpenPopup(), node->IsMultiLine(), node->AndroidInputType(),
      node->AndroidLiveRegionType(),
      GetCanonicalJNIString(env, node->GetAndroidContentInvalidErrorMessage()),
      node->ClickableScore(), GetCanonicalJNIString(env, node->GetCSSDisplay()),
      base::android::ConvertUTF16ToJavaString(env, node->GetBrailleLabel()),
      GetCanonicalJNIString(env, node->GetBrailleRoleDescription()),
      node->ExpandedState(), node->GetChecked(),
      base::android::ToJavaIntArray(env, node->GetLabelledByAndroidIds()));
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoTextWithFormatting(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  bool is_link = ui::IsLink(node->GetRole());
  TextFormattingMetricsRecorder recorder;
  recorder.StartTimer(TextFormattingMetric::kTotalDuration);

  recorder.StartTimer(TextFormattingMetric::kCheckAXFocusDuration);
  std::unique_ptr<ui::AXStyleData> style_data;
  if (IsAccessibilityFocused(node)) {
    style_data = std::make_unique<ui::AXStyleData>();
  }
  recorder.StopTimer(TextFormattingMetric::kCheckAXFocusDuration);

  recorder.StartTimer(TextFormattingMetric::kGetTextContentDuration);
  std::u16string text = node->GetSubstringTextContentUTF16(
      /*min_length=*/std::nullopt, style_data.get());
  recorder.StopTimer(TextFormattingMetric::kGetTextContentDuration);

  recorder.StartTimer(TextFormattingMetric::kToJavaDataDuration);
  ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>> java_suggestions;
  ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>> java_links;
  ScopedJavaLocalRef<JMap<JFloat, JArray<JArray<int32_t>>>> java_text_sizes;
  ScopedJavaLocalRef<JMap<JInteger, JArray<JArray<int32_t>>>> java_text_styles;
  ScopedJavaLocalRef<JMap<JInteger, JArray<JArray<int32_t>>>>
      java_text_positions;
  ScopedJavaLocalRef<JMap<JInteger, JArray<JArray<int32_t>>>> java_fg_colors;
  ScopedJavaLocalRef<JMap<JInteger, JArray<JArray<int32_t>>>> java_bg_colors;
  ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>> java_font_families;
  ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>> java_locales;

  int ranges_count = 0;
  if (style_data) {
    java_suggestions =
        ToJavaStringRangesMap(env, style_data->suggestions, &ranges_count);
    java_links = ToJavaStringRangesMap(env, style_data->links, &ranges_count);
    java_text_sizes =
        ToJavaFloatRangesMap(env, style_data->text_sizes, &ranges_count);
    java_text_styles =
        ToJavaIntRangesMap(env, style_data->text_styles, &ranges_count);
    java_text_positions =
        ToJavaIntRangesMap(env, style_data->text_positions, &ranges_count);
    java_fg_colors =
        ToJavaIntRangesMap(env, style_data->foreground_colors, &ranges_count);
    java_bg_colors =
        ToJavaIntRangesMap(env, style_data->background_colors, &ranges_count);
    java_font_families = ToJavaCanonicalStringRangesMap(
        env, style_data->font_families, &ranges_count);
    java_locales =
        ToJavaCanonicalStringRangesMap(env, style_data->locales, &ranges_count);
  }
  recorder.StopTimer(TextFormattingMetric::kToJavaDataDuration);

  recorder.StartTimer(TextFormattingMetric::kSetAniTextDuration);
  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoText(
      env, obj, info, base::android::ConvertUTF16ToJavaString(env, text),
      is_link,
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidStateDescription()),
      base::android::ConvertUTF16ToJavaString(env,
                                              node->GetAndroidContainerTitle()),
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidContentDescription()),
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidSupplementalDescription()),
      java_suggestions, java_links, java_text_sizes, java_text_styles,
      java_text_positions, java_fg_colors, java_bg_colors, java_font_families,
      java_locales);
  recorder.StopTimer(TextFormattingMetric::kSetAniTextDuration);
  recorder.StopTimer(TextFormattingMetric::kTotalDuration);

  recorder.EmitHistograms(text.length(), !!style_data);
  if (style_data) {
    RecordTextFormattingRangeCountsForTextLengthHistogram(text, ranges_count);
    RecordTextFormattingDurationForRangeCountHistogram(
        ranges_count, recorder.GetTotalDuration());
  }
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoTextWithoutFormatting(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  bool is_link = ui::IsLink(node->GetRole());
  ScopedJavaLocalRef<jintArray> java_suggestion_starts;
  ScopedJavaLocalRef<jintArray> java_suggestion_ends;
  ScopedJavaLocalRef<jobjectArray> java_suggestion_text;
  std::vector<int> suggestion_starts;
  std::vector<int> suggestion_ends;
  node->GetSuggestions(&suggestion_starts, &suggestion_ends);

  TextFormattingMetricsRecorder recorder;
  // Don't include the time taken to get suggestions in total duration here,
  // since it's not included in the other code path.
  recorder.StartTimer(TextFormattingMetric::kTotalDuration);

  recorder.StartTimer(TextFormattingMetric::kCheckAXFocusDuration);
  bool would_have_style_data = IsAccessibilityFocused(node);
  recorder.StopTimer(TextFormattingMetric::kCheckAXFocusDuration);

  recorder.StartTimer(TextFormattingMetric::kToJavaDataDuration);
  if (suggestion_starts.size() && suggestion_ends.size()) {
    java_suggestion_starts = ToJavaIntArray(env, suggestion_starts);
    java_suggestion_ends = ToJavaIntArray(env, suggestion_ends);

    // TODO: crbug.com/425974312 - Currently we don't retrieve the text of
    // each suggestion, so store a blank string for now.
    std::vector<std::string> suggestion_text(suggestion_starts.size());
    java_suggestion_text =
        base::android::ToJavaArrayOfStrings(env, suggestion_text);
  }
  recorder.StopTimer(TextFormattingMetric::kToJavaDataDuration);

  recorder.StartTimer(TextFormattingMetric::kGetTextContentDuration);
  std::u16string text = node->GetTextContentUTF16();
  recorder.StopTimer(TextFormattingMetric::kGetTextContentDuration);

  recorder.StartTimer(TextFormattingMetric::kSetAniTextDuration);
  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoText(
      env, obj, info, base::android::ConvertUTF16ToJavaString(env, text),
      is_link
          ? base::android::ConvertUTF16ToJavaString(env, node->GetTargetUrl())
          : base::android::ConvertUTF16ToJavaString(env, std::u16string()),
      is_link,
      GetCanonicalJNIString(env, node->GetInheritedString16Attribute(
                                     ax::mojom::StringAttribute::kLanguage)),
      java_suggestion_starts, java_suggestion_ends, java_suggestion_text,
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidStateDescription()),
      base::android::ConvertUTF16ToJavaString(env,
                                              node->GetAndroidContainerTitle()),
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidContentDescription()),
      base::android::ConvertUTF16ToJavaString(
          env, node->GetAndroidSupplementalDescription()));
  recorder.StopTimer(TextFormattingMetric::kSetAniTextDuration);
  recorder.StopTimer(TextFormattingMetric::kTotalDuration);

  recorder.EmitHistograms(text.length(), would_have_style_data);
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoText(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  if (::features::IsAccessibilityTextFormattingEnabled()) {
    PopulateAccessibilityNodeInfoTextWithFormatting(env, info, obj, node);
  } else {
    PopulateAccessibilityNodeInfoTextWithoutFormatting(env, info, obj, node);
  }
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoViewIdResourceName(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());
  std::u16string element_id;
  if (node->GetString16Attribute(ax::mojom::StringAttribute::kHtmlId,
                                 &element_id)) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoViewIdResourceName(
        env, obj, info,
        base::android::ConvertUTF16ToJavaString(env, element_id));
  }
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoCollectionInfo(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  if (node->IsCollection()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoCollectionInfo(
        env, obj, info,
        /* rowCount= */ node->RowCount().value_or(0),
        /* columnCount= */ node->ColumnCount().value_or(0),
        /* isHierarchical= */ node->IsHierarchical(),
        /* selectionMode= */ node->GetSelectionMode());
  }
}

void WebContentsAccessibilityBase::
    PopulateAccessibilityNodeInfoCollectionItemInfo(
        JNIEnv* env,
        JavaRef<JAccessibilityNodeInfoCompat> info,
        JavaRef<JAccessibilityNodeInfoBuilder> obj,
        BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  if (node->IsCollectionItem() || node->IsTableHeader()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoCollectionItemInfo(
        env, obj, info,
        /* rowIndex= */ node->RowIndex().value_or(0),
        /* rowSpan= */ node->RowSpan().value_or(0),
        /* columnIndex= */ node->ColumnIndex().value_or(0),
        /* columnSpan= */ node->ColumnSpan().value_or(0),
        /* sortDirection= */ node->GetSortDirection());
  }
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoRangeInfo(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  // For sliders that are numeric, use the AccessibilityNodeInfo.RangeInfo
  // object as expected. But for non-numeric ranges (e.g. "small", "medium",
  // "large"), do not set the RangeInfo object and instead rely on announcing
  // the aria-valuetext value, which will be included in the node's text value.
  if (node->IsRangeControlWithoutAriaValueText()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoRangeInfo(
        env, obj, info,
        /* rangeType= */ node->AndroidRangeType(),
        /* min= */ node->RangeMin(),
        /* max= */ node->RangeMax(),
        /* current= */ node->RangeCurrentValue());
  }
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoPaneTitle(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  if (node->ShouldUsePaneTitle()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoPaneTitle(
        env, obj, info,
        base::android::ConvertUTF16ToJavaString(env,
                                                node->GetAndroidPaneTitle()));
  }
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoSelection(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  if (node->IsTextField()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoSelectionAttrs(
        env, obj, info,
        /* selectionStart= */ node->GetSelectionStart(),
        /* selectionEnd= */ node->GetSelectionEnd());
  }

  // The selection of the whole page is only exposed on the root of the main
  // frame's tree.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootManagerIfMainFrameRoot(node);
  if (!root_manager) {
    return;
  }

  BrowserAccessibilityManagerAndroid* focused_manager =
      root_manager->GetManagerForFocusedFrame();
  if (!focused_manager) {
    return;
  }

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> selection =
      focused_manager->GetSelectionRange();

  if (selection.has_value()) {
    Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoExtendedSelectionAttrs(
        env, obj, info, selection->anchor.node->GetUniqueId(),
        selection->anchor.offset,
        static_cast<int32_t>(selection->anchor.offset_type),
        selection->focus.node->GetUniqueId(), selection->focus.offset,
        static_cast<int32_t>(selection->focus.offset_type));
    return;
  }
  Java_AccessibilityNodeInfoBuilder_clearAccessibilityNodeInfoExtendedSelectionAttrs(
      env, obj, info);
}

void WebContentsAccessibilityBase::PopulateAccessibilityNodeInfoMathAttributes(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    JavaRef<JAccessibilityNodeInfoBuilder> obj,
    BrowserAccessibilityAndroid* node) {
  CHECK(!obj.is_null());

  const std::string& math_tag = node->GetMathTag();
  if (math_tag.empty()) {
    return;
  }

  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoMathAttributes(
      env, obj, info, base::android::ConvertUTF8ToJavaString(env, math_tag),
      base::android::ConvertUTF8ToJavaString(env, node->GetMathIntent()),
      base::android::ConvertUTF8ToJavaString(env, node->GetMathArg()));
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetExtendedSelection(JNIEnv* env,
                                                   int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return nullptr;
  }

  // This getter mirrors the extended selection attributes set by
  // `PopulateAccessibilityNodeInfoSelection`, which expose the selection of the
  // whole page on the root of the main frame. The selection of the page is the
  // selection of the focused frame, so it is returned independently of the
  // frame that `unique_id` belongs to. `unique_id` is only used to confirm that
  // the node is still alive.
  // Unlike the actions that change the selection, this getter accepts any node
  // rather than only the root of the main frame's tree, because
  // `AccessibilityNodeInfoUtils#toString` calls it for every node, to annotate
  // a node that is an endpoint of the selection. The returned selection is the
  // same for every node.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return nullptr;
  }

  BrowserAccessibilityManagerAndroid* focused_manager =
      root_manager->GetManagerForFocusedFrame();
  if (!focused_manager) {
    return nullptr;
  }

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> selection =
      focused_manager->GetSelectionRange();
  if (!selection.has_value()) {
    return nullptr;
  }

  const int anchor_unique_id = selection->anchor.node->GetUniqueId();
  const int focus_unique_id = selection->focus.node->GetUniqueId();

  int selection_data[] = {anchor_unique_id,
                          selection->anchor.offset,
                          static_cast<int>(selection->anchor.offset_type),
                          focus_unique_id,
                          selection->focus.offset,
                          static_cast<int>(selection->focus.offset_type)};
  return ToJavaIntArray(env, selection_data);
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetSelectionAsTextOffsetsForNode(
    JNIEnv* env,
    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node || node->IsIgnored()) {
    return nullptr;
  }

  if (node->IsAtomicTextField()) {
    int sel_start = ui::kAXAndroidUndefinedSelectionIndex;
    int sel_end = ui::kAXAndroidUndefinedSelectionIndex;
    node->GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart, &sel_start);
    node->GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd, &sel_end);
    if (sel_start == ui::kAXAndroidUndefinedSelectionIndex &&
        sel_end == ui::kAXAndroidUndefinedSelectionIndex) {
      return nullptr;
    }
    int selection_data[] = {sel_start, sel_end};
    return ToJavaIntArray(env, selection_data);
  }

  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return nullptr;
  }
  BrowserAccessibilityManagerAndroid* focused_manager =
      root_manager->GetManagerForFocusedFrame();
  if (!focused_manager) {
    return nullptr;
  }

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> selection =
      focused_manager->GetSelectionRange();
  if (!selection.has_value()) {
    return nullptr;
  }

  // Only a node of the frame that owns the selection can report offsets for it.
  // Both endpoints are inside that frame, so either one identifies it.
  if (selection->anchor.node->manager() != node->manager()) {
    return nullptr;
  }

  int anchor_offset =
      ResolvePositionToTextOffsetForNode(selection->anchor, node);
  int focus_offset = ResolvePositionToTextOffsetForNode(selection->focus, node);

  if (anchor_offset == ui::kAXAndroidUndefinedSelectionIndex &&
      focus_offset == ui::kAXAndroidUndefinedSelectionIndex) {
    return nullptr;
  }
  int selection_data[] = {anchor_offset, focus_offset};
  return ToJavaIntArray(env, selection_data);
}

bool WebContentsAccessibilityBase::PopulateAccessibilityNodeInfo(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    int32_t unique_id) {
  if (!GetRootBrowserAccessibilityManager()) {
    return false;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node || node->IsIgnored()) {
    return false;
  }

  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> wcai_obj =
      GetJavaObject(env);
  if (wcai_obj.is_null()) {
    return false;
  }
  ScopedJavaLocalRef<JAccessibilityNodeInfoBuilder> obj =
      Java_WebContentsAccessibilityImpl_getAccessibilityNodeInfoBuilder(
          env, wcai_obj);
  if (obj.is_null()) {
    return false;
  }

  int parent_id = ui::kAXAndroidInvalidViewId;
  auto* parent_node =
      static_cast<BrowserAccessibilityAndroid*>(node->PlatformGetParent());
  if (parent_node) {
    parent_id = parent_node->GetUniqueId();
  }

  PopulateAccessibilityNodeInfoChildIds(env, info, obj, node);
  PopulateAccessibilityNodeInfoBooleanAttributes(env, info, obj, node);
  PopulateAccessibilityNodeInfoActionAttributes(env, info, obj, node);
  PopulateAccessibilityNodeInfoBaseAttributes(env, info, obj, node, parent_id);
  PopulateAccessibilityNodeInfoText(env, info, obj, node);
  PopulateAccessibilityNodeInfoViewIdResourceName(env, info, obj, node);
  PopulateAccessibilityNodeInfoCollectionInfo(env, info, obj, node);
  PopulateAccessibilityNodeInfoCollectionItemInfo(env, info, obj, node);
  PopulateAccessibilityNodeInfoRangeInfo(env, info, obj, node);
  PopulateAccessibilityNodeInfoPaneTitle(env, info, obj, node);
  PopulateAccessibilityNodeInfoSelection(env, info, obj, node);
  if (features::IsAccessibilityAndroidMathEnabled()) {
    PopulateAccessibilityNodeInfoMathAttributes(env, info, obj, node);
  }
  UpdateAccessibilityNodeInfoBoundsRect(env, obj, info, unique_id, node);

  return true;
}

bool WebContentsAccessibilityBase::PopulateAccessibilityEvent(
    JNIEnv* env,
    JavaRef<JAccessibilityEvent> event,
    int32_t unique_id,
    int32_t event_type) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node || node->IsIgnored()) {
    return false;
  }

  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return false;
  }

  // We will always set boolean, classname, list and scroll attributes.
  Java_WebContentsAccessibilityImpl_setAccessibilityEventBaseAttributes(
      env, obj, event, node->IsChecked(), node->IsEnabled(),
      node->IsPasswordField(), node->IsScrollable(),
      node->GetItemIndex().value_or(0), node->GetItemCount().value_or(0),
      node->GetScrollX(), node->GetScrollY(), node->GetMaxScrollX(),
      node->GetMaxScrollY(), GetCanonicalJNIString(env, node->GetClassName()));

  switch (event_type) {
    case ANDROID_ACCESSIBILITY_EVENT_TEXT_CHANGED: {
      std::u16string before_text = node->GetTextChangeBeforeText();
      std::u16string text = node->GetTextContentUTF16();
      int from_index = node->GetTextChangeFromIndex();
      int added_count = node->GetTextChangeAddedCount();
      int removed_count = node->GetTextChangeRemovedCount();

      // Bypass text diff logic for custom spinbuttons, or for native
      // spinbuttons when explicitly triggered by an increment/decrement intent
      // (e.g. arrow keys). This forces TalkBack to announce the full string.
      bool is_spin_button = node->GetRole() == ax::mojom::Role::kSpinButton;
      bool is_native_spinbutton =
          node->GetStringAttribute(ax::mojom::StringAttribute::kInputType) ==
          "number";
      bool is_custom_spinbutton = is_spin_button && !is_native_spinbutton;

      if ((is_custom_spinbutton ||
           (is_native_spinbutton && should_announce_full_text_)) &&
          !text.empty()) {
        before_text = std::u16string();
        from_index = 0;
        added_count = text.length();
        removed_count = 0;
      }

      Java_WebContentsAccessibilityImpl_setAccessibilityEventTextChangedAttrs(
          env, obj, event, from_index, added_count, removed_count,
          base::android::ConvertUTF16ToJavaString(env, before_text),
          base::android::ConvertUTF16ToJavaString(env, text));
      break;
    }
    case ANDROID_ACCESSIBILITY_EVENT_TEXT_SELECTION_CHANGED: {
      // Selection details are set as an extended selection on the node's root.
      // For backward compatibility (before extended selection was supported),
      // they are also set as event properties for editable nodes.
      if (node->IsTextField()) {
        std::u16string text = node->GetTextContentUTF16();
        int selection_start = node->GetSelectionStart();
        int selection_end = node->GetSelectionEnd();
        if (selection_start == ui::kAXAndroidUndefinedSelectionIndex ||
            selection_end == ui::kAXAndroidUndefinedSelectionIndex) {
          return false;
        }
        Java_WebContentsAccessibilityImpl_setAccessibilityEventSelectionAttrs(
            env, obj, event, selection_start, selection_end,
            node->GetEditableTextLength(),
            base::android::ConvertUTF16ToJavaString(env, text));
      }
      break;
    }
    default:
      break;
  }

  return true;
}

bool WebContentsAccessibilityBase::Click(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  // If it's a heading consisting of only a link or a heading nested in a link,
  // click the link.
  BrowserAccessibilityAndroid* heading_link_or_link_heading_node =
      node->GetHeadingLinkOrLinkHeading();
  if (heading_link_or_link_heading_node != nullptr) {
    node = heading_link_or_link_heading_node;
  }

  // Only perform the default action on a node that is enabled. Having the
  // ACTION_CLICK action on the node is not sufficient, since TalkBack won't
  // announce a control as disabled unless it's also marked as clickable, so
  // disabled nodes are secretly clickable if we do not check here.
  // Children of disabled controls/widgets will also have the click action, so
  // ensure that parents/ancestry chain is enabled as well.
  if (node->IsEnabled() && !node->IsDisabledDescendant()) {
    node->manager()->DoDefaultAction(*node);
    return true;
  }
  return false;
}

bool WebContentsAccessibilityBase::Expand(JNIEnv* env, int32_t id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(id);
  if (!node) {
    return false;
  }
  node->manager()->Expand(*node);
  return true;
}

bool WebContentsAccessibilityBase::Collapse(JNIEnv* env, int32_t id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(id);
  if (!node) {
    return false;
  }
  node->manager()->Collapse(*node);
  return true;
}

bool WebContentsAccessibilityBase::Focus(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  node->manager()->SetFocus(*node);
  return true;
}

bool WebContentsAccessibilityBase::Blur(JNIEnv* env) {
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager()) {
    root_manager->SetFocus(*root_manager->GetBrowserAccessibilityRoot());
    return true;
  }
  return false;
}

int32_t WebContentsAccessibilityBase::GetFocus(JNIEnv* env) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return ui::kInvalidAXNodeID;
  }

  ui::BrowserAccessibility* current_focus = root_manager->GetFocus();
  // Return `ui::kInvalidAXNodeID` for ignored nodes because
  // `PopulateAccessibilityNodeInfo()` rejects them and an ancestor does not
  // hold input focus.
  if (!current_focus || current_focus->IsIgnored()) {
    return ui::kInvalidAXNodeID;
  }
  return static_cast<BrowserAccessibilityAndroid*>(current_focus)
      ->GetUniqueId();
}

bool WebContentsAccessibilityBase::ScrollToMakeNodeVisible(JNIEnv* env,
                                                           int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  // Scroll the node's full layout bounding box into view without specifying a
  // subfocus rectangle.
  node->manager()->ScrollToMakeVisible(*node);
  return true;
}

bool WebContentsAccessibilityBase::SetTextFieldValue(JNIEnv* env,
                                                     int32_t unique_id,
                                                     JavaRef<jstring> value) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  node->manager()->SetValue(*node,
                            base::android::ConvertJavaStringToUTF8(env, value));
  return true;
}

bool WebContentsAccessibilityBase::SetSelection(JNIEnv* env,
                                                int32_t unique_id,
                                                int32_t start,
                                                int32_t end) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  node->manager()->SetSelection(ui::BrowserAccessibility::AXRange(
      node->CreatePositionForSelectionAt(start),
      node->CreatePositionForSelectionAt(end)));
  return true;
}

bool WebContentsAccessibilityBase::SetExtendedSelection(
    JNIEnv* env,
    int32_t id,
    int32_t start_node_id,
    int32_t start_node_offset,
    int32_t start_offset_type,
    int32_t end_node_id,
    int32_t end_node_offset,
    int32_t end_offset_type) {
  std::optional<ExtendedSelectionOffsetType> start_offset_enum =
      AsExtendedSelectionOffsetType(start_offset_type);
  if (!start_offset_enum) {
    return false;
  }

  std::optional<ExtendedSelectionOffsetType> end_offset_enum =
      AsExtendedSelectionOffsetType(end_offset_type);
  if (!end_offset_enum) {
    return false;
  }

  // The selection of the whole page is exposed on the root of the main frame's
  // tree. The action is only accepted on that node, so that it is performed on
  // the same node that the selection is read from.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootManagerIfMainFrameRoot(GetAXFromUniqueID(id));
  if (!root_manager) {
    return false;
  }

  BrowserAccessibilityAndroid* start_node = GetAXFromUniqueID(start_node_id);
  BrowserAccessibilityAndroid* end_node = GetAXFromUniqueID(end_node_id);
  // Callers can sometimes request selection on an ignored node (e.g. from
  // stale caches). This will crash when computing text offsets or querying
  // child counts, so strictly reject it here.
  if (!start_node || !end_node || start_node->IsIgnored() ||
      end_node->IsIgnored()) {
    return false;
  }

  // Text offsets are not supported for nodes that are not text selectable.
  if (start_offset_enum == ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT &&
      !start_node->IsTextSelectable()) {
    return false;
  }

  if (end_offset_enum == ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT &&
      !end_node->IsTextSelectable()) {
    return false;
  }

  ui::BrowserAccessibility::AXPosition start_position =
      root_manager->ConvertAndroidSelectionPositionToChrome(
          start_node, start_node_offset, *start_offset_enum);
  if (start_position->IsNullPosition()) {
    return false;
  }

  ui::BrowserAccessibility::AXPosition end_position =
      root_manager->ConvertAndroidSelectionPositionToChrome(
          end_node, end_node_offset, *end_offset_enum);
  if (end_position->IsNullPosition()) {
    return false;
  }

  if (!IsSelectionPositionValid(start_position) ||
      !IsSelectionPositionValid(end_position)) {
    return false;
  }

  if (!IsSelectionValid(start_position, end_position)) {
    return false;
  }

  ui::BrowserAccessibilityManager* selection_manager =
      ui::BrowserAccessibilityManager::FromID(start_position->tree_id());
  if (!selection_manager) {
    return false;
  }

  // The exposed selection is the selection of the focused frame, so the frame
  // that owns the new selection is focused first, as selecting with a pointer
  // would do. The frame is only focused if it is not focused already, to avoid
  // blurring an element that is focused in it. Both actions are sent to the
  // same renderer frame, which performs them in order.
  // TODO(crbug.com/481134054): Consider focusing the frame in the renderer, as
  // part of applying the selection. That would make the two steps atomic, so
  // that the focus does not move when the renderer rejects the selection, and
  // would close the same gap for assistive technologies on other platforms.
  // It would however change the behavior of setting the selection on all
  // platforms, and needs changes in Blink.
  if (root_manager->GetManagerForFocusedFrame() != selection_manager) {
    ui::BrowserAccessibility* frame_root =
        selection_manager->GetBrowserAccessibilityRoot();
    if (!frame_root) {
      return false;
    }
    selection_manager->SetFocus(*frame_root);
  }

  selection_manager->SetSelection(ui::BrowserAccessibility::AXRange(
      std::move(start_position), std::move(end_position)));
  return true;
}

bool WebContentsAccessibilityBase::ClearExtendedSelection(JNIEnv* env,
                                                          int32_t id) {
  // The action is only accepted on the root of the main frame's tree, for the
  // same reason as in `SetExtendedSelection`.
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootManagerIfMainFrameRoot(GetAXFromUniqueID(id));
  if (!root_manager) {
    return false;
  }

  // The exposed selection is the selection of the focused frame, so that is the
  // frame to clear it from, otherwise the action reaches a renderer frame that
  // does not own the exposed selection.
  BrowserAccessibilityManagerAndroid* focused_manager =
      root_manager->GetManagerForFocusedFrame();
  if (!focused_manager || !focused_manager->GetBrowserAccessibilityRoot()) {
    return false;
  }

  focused_manager->ClearSelection();
  return true;
}

bool WebContentsAccessibilityBase::PerformEditAction(JNIEnv* env,
                                                     int32_t unique_id,
                                                     int32_t action) {
  if (!features::IsAccessibilityAsyncActionsEnabled() || !web_contents_) {
    return false;
  }
  const auto ax_action = static_cast<ax::mojom::Action>(action);
  switch (ax_action) {
    case ax::mojom::Action::kCopy:
    case ax::mojom::Action::kCut:
    case ax::mojom::Action::kImeEnter:
    case ax::mojom::Action::kPaste:
      break;
    default:
      return false;
  }
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  RenderFrameHostImpl* target_rfh = nullptr;
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager();
      root_manager && node == root_manager->GetBrowserAccessibilityRoot()) {
    target_rfh = web_contents_->GetFocusedFrame();
  }
  if (!target_rfh) {
    target_rfh =
        RenderFrameHostImpl::FromAXTreeID(node->manager()->GetTreeID());
  }
  ui::BrowserAccessibilityManager* target_manager =
      target_rfh ? target_rfh->browser_accessibility_manager() : nullptr;
  ui::BrowserAccessibility* target_root =
      target_manager ? target_manager->GetBrowserAccessibilityRoot() : nullptr;
  if (!target_root) {
    return false;
  }
  WebContentsImpl* target_web_contents =
      WebContentsImpl::FromRenderFrameHostImpl(target_rfh);
  const bool should_notify_edit_action =
      target_web_contents && target_rfh->IsActive() &&
      !target_web_contents->ShouldIgnoreInputEvents() &&
      target_web_contents->GetFocusedWebContents() == target_web_contents;

  ui::AXActionData action_data;
  action_data.action = ax_action;
  action_data.target_node_id = target_root->GetId();
  target_rfh->AccessibilityPerformAction(action_data);
  if (should_notify_edit_action) {
    // Update recent interaction time (so IsClipboardPasteAllowed() permits
    // ACTION_PASTE in Chrome and WebView) and notify
    // WebContentsObserver::OnPaste on the owning focused WebContentsImpl after
    // dispatching the async action IPC so `target_rfh` is not used after
    // synchronous observers.
    target_web_contents->NotifyEditAction(ax_action ==
                                          ax::mojom::Action::kPaste);
  }
  ui::AXPlatform::GetInstance().OnActionFromAssistiveTech();
  return true;
}

bool WebContentsAccessibilityBase::AdjustSlider(JNIEnv* env,
                                                int32_t unique_id,
                                                bool increment) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  BrowserAccessibilityAndroid* android_node =
      static_cast<BrowserAccessibilityAndroid*>(node);

  if (!android_node->IsSlider() || !android_node->IsEnabled()) {
    return false;
  }
  // TODO(crbug.com/498286808): Explore Android granular scrolling APIs.
  if (increment) {
    node->manager()->Increment(*node);
  } else {
    node->manager()->Decrement(*node);
  }
  return true;
}

bool WebContentsAccessibilityBase::ShowContextMenu(JNIEnv* env,
                                                   int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  node->manager()->ShowContextMenu(*node);
  return true;
}

bool WebContentsAccessibilityBase::ShowTooltip(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (node) {
    node->manager()->ShowTooltip(*node);
    tooltip_showing_unique_id_ = unique_id;
    return true;
  }
  return false;
}

bool WebContentsAccessibilityBase::HideTooltip(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  const bool is_tracked = unique_id != ui::kAXAndroidInvalidViewId &&
                          tooltip_showing_unique_id_ == unique_id;
  if (!node && is_tracked) {
    // `RequestHideTooltipAction()` clears the single tooltip on the root
    // `RenderWidgetHostViewAndroid`, so the root node works even when the node
    // is ignored, deleted, or in a child frame. This avoids tracking a separate
    // tree ID and accepts a narrow cross-process race where an OOPIF clear over
    // the main-frame pipe arrives before `UpdateTooltipFromKeyboard()` and is
    // dropped while `tooltip_text_` is still empty.
    if (BrowserAccessibilityManagerAndroid* root_manager =
            GetRootBrowserAccessibilityManager()) {
      node = static_cast<BrowserAccessibilityAndroid*>(
          root_manager->GetBrowserAccessibilityRoot());
    }
  }
  if (is_tracked) {
    // Clear tracked state now because `OnTooltipCleared()` arrives async and
    // is skipped when tooltips are disabled or in snapshot tests.
    OnTooltipCleared();
  }
  if (node) {
    node->manager()->HideTooltip(*node);
    return true;
  }
  return false;
}

void WebContentsAccessibilityBase::OnTooltipCleared() {
  tooltip_showing_unique_id_ = ui::kAXAndroidInvalidViewId;
}

int32_t WebContentsAccessibilityBase::FindElementType(
    JNIEnv* env,
    int32_t start_id,
    JavaRef<jstring> element_type_str,
    bool forwards,
    bool can_wrap_to_last_element,
    bool use_default_predicate,
    bool is_known_screen_reader_enabled,
    bool is_only_one_accessibility_service_enabled) {
  base::ElapsedTimer timer;
  BrowserAccessibilityAndroid* start_node = GetAXFromUniqueID(start_id);
  if (!start_node) {
    return ui::kInvalidAXNodeID;
  }

  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return ui::kInvalidAXNodeID;
  }

  ui::BrowserAccessibility* root = root_manager->GetBrowserAccessibilityRoot();
  if (!root) {
    return ui::kInvalidAXNodeID;
  }

  // If |element_type_str| was empty, we can skip to the default predicate.
  ui::AccessibilityMatchPredicate predicate;
  std::u16string element_type;
  if (use_default_predicate) {
    predicate = AllInterestingNodesPredicate;
    element_type = u"DEFAULT";
  } else {
    element_type =
        base::android::ConvertJavaStringToUTF16(env, element_type_str);
    if (std::optional<int> ret =
            MaybeFindRowColumn(start_node, element_type, forwards);
        ret) {
      ui::BrowserAccessibility* node = start_node->manager()->GetFromID(*ret);
      if (node) {
        const BrowserAccessibilityAndroid* android_node =
            static_cast<const BrowserAccessibilityAndroid*>(node);
        // Per the W3C ARIA APG for grids[1], if a table/grid cell contains a
        // single interactive widget, focus should be delegated to that widget.
        // This logic is safely restricted to tables/grids via
        // MaybeFindRowColumn().
        // [1] https://www.w3.org/WAI/ARIA/apg/patterns/grid/#gridNav_focus
        if (const BrowserAccessibilityAndroid* sole_interesting_node =
                android_node->GetSoleInterestingNodeFromSubtree()) {
          android_node = sole_interesting_node;
        }
        return android_node->GetUniqueId();
      }
      return ui::kInvalidAXNodeID;
    }

    predicate = PredicateForSearchKey(element_type);
  }

  // Record the type of element that was used for navigation, splitting by
  // whether or not a screen reader was running to see how frequently other apps
  // use this functionality.
  if (is_known_screen_reader_enabled &&
      is_only_one_accessibility_service_enabled) {
    base::UmaHistogramEnumeration(
        "Accessibility.Android.FindElementType.Usage2.TalkBack",
        EnumForPredicate(element_type));
  } else if (is_known_screen_reader_enabled) {
    base::UmaHistogramEnumeration(
        "Accessibility.Android.FindElementType.Usage2."
        "TalkBackWithOtherAT",
        EnumForPredicate(element_type));
  } else {
    // When TalkBack isn't running, split by AXMode (for TB we know we will for
    // sure be in a mode with kExtendedProperties).
    BrowserAccessibilityStateImpl* accessibility_state =
        BrowserAccessibilityStateImpl::GetInstance();
    ui::AXMode mode = web_contents_
                          ? web_contents_->GetAccessibilityMode()
                          : accessibility_state->GetAccessibilityMode();
    std::string suffix;

    if (mode == ui::kAXModeBasic) {
      suffix = "Basic";
    } else if (mode == ui::kAXModeWebContentsOnly) {
      suffix = "WebContentsOnly";
    } else if (mode == ui::kAXModeFormControls) {
      suffix = "FormControls";
    } else {
      suffix = "Unnamed";
    }

    base::UmaHistogramEnumeration(
        "Accessibility.Android.FindElementType.Usage2.NoTalkBack." + suffix,
        EnumForPredicate(element_type));
  }

  ui::OneShotAccessibilityTreeSearch tree_search(root);
  tree_search.SetStartNode(start_node);
  tree_search.SetDirection(forwards
                               ? ui::OneShotAccessibilityTreeSearch::FORWARDS
                               : ui::OneShotAccessibilityTreeSearch::BACKWARDS);
  tree_search.SetResultLimit(1);
  tree_search.SetImmediateDescendantsOnly(false);
  tree_search.SetCanWrapToLastElement(can_wrap_to_last_element);
  tree_search.SetOnscreenOnly(false);
  tree_search.AddPredicate(predicate);

  if (tree_search.CountMatches() == 0) {
    return ui::kInvalidAXNodeID;
  }

  auto* android_node =
      static_cast<BrowserAccessibilityAndroid*>(tree_search.GetMatchAtIndex(0));
  int32_t element_id = android_node->GetUniqueId();

  // Navigate forwards to the autofill popup's proxy node if focus is currently
  // on the element hosting the autofill popup. Once within the popup, a back
  // press will navigate back to the element hosting the popup. If user swipes
  // past last suggestion in the popup, or swipes left from the first suggestion
  // in the popup, we will navigate to the element that is the next element in
  // the document after the element hosting the popup.
  if (forwards && start_id == g_element_hosting_autofill_popup_unique_id &&
      g_autofill_popup_proxy_node) {
    g_element_after_element_hosting_autofill_popup_unique_id = element_id;
    auto* proxy_android_node =
        static_cast<BrowserAccessibilityAndroid*>(g_autofill_popup_proxy_node);
    return proxy_android_node->GetUniqueId();
  }

  base::UmaHistogramCustomMicrosecondsTimes(
      "Accessibility.Android.Performance.OneShotTreeSearch",
      base::Microseconds(timer.Elapsed().InMicrosecondsF()),
      base::Microseconds(1), base::Microseconds(1000), 80);
  return element_id;
}

bool WebContentsAccessibilityBase::MoveAtGranularity(JNIEnv* env,
                                                     int32_t granularity,
                                                     bool extend_selection,
                                                     int32_t unique_id,
                                                     int32_t cursor_index,
                                                     bool forwards) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return false;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  int32_t start_index = -1;
  int end_index = -1;
  bool success =
      forwards ? root_manager->NextAtGranularity(granularity, cursor_index,
                                                 node, &start_index, &end_index)
               : root_manager->PreviousAtGranularity(
                     granularity, cursor_index, node, &start_index, &end_index);

  if (success) {
    ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
    if (obj.is_null()) {
      return false;
    }
    Java_WebContentsAccessibilityImpl_finishGranularityMove(
        env, obj,
        base::android::ConvertUTF16ToJavaString(env,
                                                node->GetTextContentUTF16()),
        extend_selection, start_index, end_index, forwards);
    return true;
  }
  return false;
}

int32_t WebContentsAccessibilityBase::GetTextLength(JNIEnv* env,
                                                    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return -1;
  }
  std::u16string text = node->GetTextContentUTF16();
  return text.size();
}

void WebContentsAccessibilityBase::AddSpellingErrorForTesting(
    JNIEnv* env,
    int32_t unique_id,
    int32_t start_offset,
    int32_t end_offset) {
  ui::BrowserAccessibility* node = GetAXFromUniqueID(unique_id);
  CHECK(node);

  while (node->GetRole() != ax::mojom::Role::kStaticText &&
         node->InternalChildCount() > 0) {
    node = node->InternalChildrenBegin().get();
  }

  CHECK(node->GetRole() == ax::mojom::Role::kStaticText);
  std::u16string text = node->GetTextContentUTF16();
  CHECK_LT(start_offset, static_cast<int>(text.size()));
  CHECK_LE(end_offset, static_cast<int>(text.size()));

  ui::AXNodeData data = node->GetData();
  data.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts,
                           {start_offset});
  data.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds,
                           {end_offset});
  data.AddIntListAttribute(
      ax::mojom::IntListAttribute::kMarkerTypes,
      {static_cast<int>(ax::mojom::MarkerType::kSuggestion)});
  node->node()->SetData(data);
}

void WebContentsAccessibilityBase::RecordInlineTextBoxMetrics(bool from_focus) {
  // Track the current AXMode via UMA. We do this here and not in the
  // manager so that we can get a signal of whether we are making requests
  // for modes that don't have kInlineTextBoxes mode flag.
  BrowserAccessibilityStateImpl* accessibility_state =
      BrowserAccessibilityStateImpl::GetInstance();
  ui::AXMode mode = web_contents_ ? web_contents_->GetAccessibilityMode()
                                  : accessibility_state->GetAccessibilityMode();

  ui::AXMode::BundleHistogramValue bundle;
  // Clear out any modes that will confuse the bundle detection.
  mode &= ui::kAXModeComplete | ui::kAXModeFormControls;

  if (mode == ui::kAXModeBasic) {
    bundle = ui::AXMode::BundleHistogramValue::kBasic;
  } else if (mode == ui::kAXModeWebContentsOnly) {
    bundle = ui::AXMode::BundleHistogramValue::kWebContentsOnly;
  } else if (mode == ui::kAXModeComplete) {
    bundle = ui::AXMode::BundleHistogramValue::kComplete;
  } else if (mode == ui::kAXModeFormControls) {
    bundle = ui::AXMode::BundleHistogramValue::kFormControls;
  } else {
    bundle = ui::AXMode::BundleHistogramValue::kUnnamed;
  }

  if (from_focus) {
    base::UmaHistogramEnumeration(
        "Accessibility.Android.InlineTextBoxes.Bundle.FromFocus", bundle);
  } else {
    base::UmaHistogramEnumeration(
        "Accessibility.Android.InlineTextBoxes.Bundle.ExtraData", bundle);
  }
}

void WebContentsAccessibilityBase::MoveAccessibilityFocus(
    JNIEnv* env,
    int32_t old_unique_id,
    int32_t new_unique_id) {
  BrowserAccessibilityAndroid* old_node = GetAXFromUniqueID(old_unique_id);
  if (old_node) {
    old_node->manager()->ClearAccessibilityFocus(*old_node);
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(new_unique_id);
  if (!node) {
    return;
  }

  int32_t new_dialog_id = ui::kAXAndroidInvalidViewId;
  BrowserAccessibilityAndroid* dialog_ancestor = GetDialogAncestor(node);
  if (dialog_ancestor) {
    new_dialog_id = dialog_ancestor->GetUniqueId();
  }
  // TODO: Follow up with TalkBack to verify if TalkBack should announce
  // pane closed when transitioning directly from one dialog to another.
  if (new_dialog_id != active_dialog_unique_id_) {
    if (active_dialog_unique_id_ != ui::kAXAndroidInvalidViewId) {
      HandlePaneClosed(active_dialog_unique_id_);
    }
    if (new_dialog_id != ui::kAXAndroidInvalidViewId &&
        new_dialog_id != last_opened_dialog_unique_id_) {
      HandlePaneOpened(new_dialog_id);
    }
    active_dialog_unique_id_ = new_dialog_id;
  }
  // Sync `last_opened_dialog_unique_id_` to the focus target's dialog. If a
  // non-modal dialog appeared and focus then moves elsewhere, this resets
  // deduplication so entering that dialog later still announces it.
  last_opened_dialog_unique_id_ = new_dialog_id;

  node->manager()->SetAccessibilityFocus(*node);

  // When Android sets accessibility focus to a node, we load inline text
  // boxes for that node so that subsequent requests for character bounding
  // boxes will succeed. However, don't do that for the root of the tree,
  // as that will result in loading inline text boxes for the whole tree.
  if (node != node->manager()->GetBrowserAccessibilityRoot()) {
    node->manager()->LoadInlineTextBoxes(*node);
    RecordInlineTextBoxMetrics(/*from_focus=*/true);
  }
}

bool WebContentsAccessibilityBase::SetSequentialFocusStartingPoint(
    JNIEnv* env,
    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }
  node->manager()->SetSequentialFocusNavigationStartingPoint(*node);
  return true;
}

bool WebContentsAccessibilityBase::IsSlider(JNIEnv* env, int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->GetRole() == ax::mojom::Role::kSlider;
}

void WebContentsAccessibilityBase::OnAutofillPopupDisplayed(JNIEnv* env) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return;
  }

  ui::BrowserAccessibility* current_focus = root_manager->GetFocus();
  if (!current_focus) {
    return;
  }

  DeleteAutofillPopupProxy();

  // The node has no parent in the tree, and its id is not important as long as
  // it is valid.
  ui::AXNodeID id = ~ui::kInvalidAXNodeID;
  g_autofill_popup_proxy_node_ax_node =
      new ui::AXNode(root_manager->ax_tree(), /*parent=*/nullptr, id,
                     /*index_in_parent=*/0);
  ui::AXNodeData ax_node_data;
  ax_node_data.id = id;
  ax_node_data.role = ax::mojom::Role::kMenu;
  ax_node_data.SetName("Autofill");
  ax_node_data.SetRestriction(ax::mojom::Restriction::kReadOnly);
  ax_node_data.AddState(ax::mojom::State::kFocusable);
  ax_node_data.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, false);
  g_autofill_popup_proxy_node_ax_node->SetData(ax_node_data);
  g_autofill_popup_proxy_node =
      ui::BrowserAccessibility::Create(g_autofill_popup_proxy_node_ax_node)
          .release();

  auto* android_node = static_cast<BrowserAccessibilityAndroid*>(current_focus);

  g_element_hosting_autofill_popup_unique_id = android_node->GetUniqueId();
}

void WebContentsAccessibilityBase::OnAutofillPopupDismissed(JNIEnv* env) {
  g_element_hosting_autofill_popup_unique_id = -1;
  g_element_after_element_hosting_autofill_popup_unique_id = -1;
  DeleteAutofillPopupProxy();
}

int32_t
WebContentsAccessibilityBase::GetIdForElementAfterElementHostingAutofillPopup(
    JNIEnv* env) {
  if (g_element_after_element_hosting_autofill_popup_unique_id == -1 ||
      !GetAXFromUniqueID(
          g_element_after_element_hosting_autofill_popup_unique_id)) {
    return ui::kInvalidAXNodeID;
  }

  return g_element_after_element_hosting_autofill_popup_unique_id;
}

bool WebContentsAccessibilityBase::IsAutofillPopupNode(JNIEnv* env,
                                                       int32_t unique_id) {
  auto* android_node =
      static_cast<BrowserAccessibilityAndroid*>(g_autofill_popup_proxy_node);

  return g_autofill_popup_proxy_node &&
         android_node->GetUniqueId() == unique_id;
}

bool WebContentsAccessibilityBase::Scroll(JNIEnv* env,
                                          int32_t unique_id,
                                          int direction,
                                          bool is_page_scroll) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->Scroll(direction, is_page_scroll);
}

bool WebContentsAccessibilityBase::SetRangeValue(JNIEnv* env,
                                                 int32_t unique_id,
                                                 float value) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  BrowserAccessibilityAndroid* android_node =
      static_cast<BrowserAccessibilityAndroid*>(node);

  if (!android_node->GetData().IsRangeValueSupported()) {
    return false;
  }

  float min =
      node->GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange);
  float max =
      node->GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange);
  if (max <= min) {
    return false;
  }

  value = std::clamp(value, min, max);
  node->manager()->SetValue(*node, base::NumberToString(value));
  return true;
}

bool WebContentsAccessibilityBase::AreInlineTextBoxesLoaded(JNIEnv* env,
                                                            int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  return node->AreInlineTextBoxesLoaded();
}

void WebContentsAccessibilityBase::LoadInlineTextBoxes(JNIEnv* env,
                                                       int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (node) {
    node->manager()->LoadInlineTextBoxes(*node);
    RecordInlineTextBoxMetrics(/*from_focus=*/false);
  }
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetCharacterBoundingBoxes(JNIEnv* env,
                                                        int32_t unique_id,
                                                        int32_t start,
                                                        int32_t len) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return nullptr;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return nullptr;
  }

  if (len <= 0 || len > kMaxCharacterBoundingBoxLen) {
    LOG(ERROR) << "Trying to request EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY "
               << "with a length of " << len << ". Valid values are between 1 "
               << "and " << kMaxCharacterBoundingBoxLen;
    return nullptr;
  }

  float dip_scale = 1 / root_manager->device_scale_factor();

  gfx::Rect object_bounds = node->GetUnclippedRootFrameBoundsRect();
  base::FixedArray<int> coords(4 * len);
  for (int i = 0; i < len; i++) {
    gfx::Rect char_bounds = node->GetUnclippedRootFrameInnerTextRangeBoundsRect(
        start + i, start + i + 1);
    if (char_bounds.IsEmpty()) {
      char_bounds = object_bounds;
    }

    char_bounds = gfx::ScaleToEnclosingRect(char_bounds, dip_scale, dip_scale);

    coords[4 * i + 0] = char_bounds.x();
    coords[4 * i + 1] = char_bounds.y();
    coords[4 * i + 2] = char_bounds.right();
    coords[4 * i + 3] = char_bounds.bottom();
  }
  return ToJavaIntArray(env, coords);
}

bool WebContentsAccessibilityBase::GetImageData(
    JNIEnv* env,
    JavaRef<JAccessibilityNodeInfoCompat> info,
    int32_t unique_id,
    bool has_sent_previous_request) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return false;
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return false;
  }

  // If this is a valid node, try to get an image data url for it.
  std::string image_data_url =
      node->GetStringAttribute(ax::mojom::StringAttribute::kImageDataUrl);
  std::string mimetype;
  std::string charset;
  std::string image_data;
  bool success = net::DataURL::Parse(GURL(image_data_url), &mimetype, &charset,
                                     &image_data);

  if (!success) {
    // If getting the image data url was not successful, then request that the
    // information be added to the node asynchronously (if it has not previously
    // been requested), and return false.
    if (!has_sent_previous_request) {
      root_manager->GetImageData(*node, kMaxImageSize);
    }

    return false;
  }

  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> wcai_obj =
      GetJavaObject(env);
  if (wcai_obj.is_null()) {
    return false;
  }
  ScopedJavaLocalRef<JAccessibilityNodeInfoBuilder> obj =
      Java_WebContentsAccessibilityImpl_getAccessibilityNodeInfoBuilder(
          env, wcai_obj);
  if (obj.is_null()) {
    return false;
  }

  // If the image data has been retrieved from the image data url successfully,
  // then convert it to a Java byte array and add it in the Bundle extras of
  // the node, and return true.
  Java_AccessibilityNodeInfoBuilder_setAccessibilityNodeInfoImageData(
      env, obj, info, base::android::ToJavaByteArray(env, image_data));

  return true;
}

int32_t WebContentsAccessibilityBase::GetPaintOrder(JNIEnv* env,
                                                    int32_t unique_id) {
  BrowserAccessibilityManagerAndroid* root_manager =
      GetRootBrowserAccessibilityManager();
  if (!root_manager) {
    return static_cast<int32_t>(0);
  }

  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return static_cast<int32_t>(0);
  }

  return static_cast<int32_t>(node->GetPaintOrder());
}

void WebContentsAccessibilityBase::RequestLayoutBasedActions(
    JNIEnv* env,
    int32_t unique_id,
    JavaRef<JAccessibilityNodeInfoCompat> info) {
  ui::BrowserAccessibility* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return;
  }

  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kRequestLayoutBasedAction;
  action_data.target_node_id = node->GetId();
  node->AccessibilityPerformAction(action_data);
}

BrowserAccessibilityManagerAndroid*
WebContentsAccessibilityBase::GetRootBrowserAccessibilityManager() const {
  if (snapshot_root_manager_) {
    return snapshot_root_manager_.get();
  }

  return static_cast<BrowserAccessibilityManagerAndroid*>(
      web_contents_->GetRootBrowserAccessibilityManager());
}

BrowserAccessibilityAndroid* WebContentsAccessibilityBase::GetAXFromUniqueID(
    int32_t unique_id) const {
  BrowserAccessibilityAndroid* node =
      BrowserAccessibilityAndroid::GetFromUniqueId(unique_id);
  if (!node) {
    return nullptr;
  }

  if (node->manager()->GetManagerForRootFrame() ==
      GetRootBrowserAccessibilityManager()) {
    return node;
  }

  return nullptr;
}

bool WebContentsAccessibilityBase::IsAccessibilityFocused(
    BrowserAccessibilityAndroid* node) const {
  if (!node) {
    return false;
  }
  if (auto* manager = GetRootBrowserAccessibilityManager()) {
    if (auto* focus = static_cast<BrowserAccessibilityAndroid*>(
            manager->GetAccessibilityFocus())) {
      return focus == node;
    }
  }
  return false;
}

void WebContentsAccessibilityBase::UpdateFrameInfo(float page_scale) {
  page_scale_ = page_scale;
  if (frame_info_initialized_) {
    return;
  }

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> obj = GetJavaObject(env);
  if (obj.is_null()) {
    return;
  }

  Java_WebContentsAccessibilityImpl_notifyFrameInfoInitialized(env, obj);
  frame_info_initialized_ = true;
}

// TODO(crbug.com/485227837): Remove experiment's methods.
bool WebContentsAccessibilityBase::
    IsNodeLikelyKnownByAndroidFrameworkForExperiment(int32_t unique_id) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWebContentsAccessibilityImpl> wcai_obj =
      GetJavaObject(env);
  if (wcai_obj.is_null()) {
    return false;
  }
  ScopedJavaLocalRef<JFakeAndroidCache> obj =
      Java_WebContentsAccessibilityImpl_getFakeAndroidCache(env, wcai_obj);
  if (obj.is_null()) {
    return false;
  }
  CHECK(features::kPreventWindowContentChangesForNodesNotLikelyInAndroid.Get());
  return Java_FakeAndroidCache_isNodeLikelyKnownByAndroidFrameworkForExperiment(
      env, obj, unique_id);
}

ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>>
WebContentsAccessibilityBase::ToJavaCanonicalStringRangesMap(
    JNIEnv* env,
    const std::optional<absl::flat_hash_map<std::string, RangePairs>>&
        text_style_map,
    int* ranges_count) {
  return ToJavaRangesMap<jstring>(
      env, text_style_map,
      &Java_AccessibilityNodeInfoUtils_setTextAttributeRangesMapStringValue,
      base::BindRepeating(
          [](WebContentsAccessibilityBase& node, JNIEnv* env,
             const std::string& value) {
            return node.GetCanonicalJNIString(env, value);
          },
          std::ref(*this), base::Unretained(env)),
      ranges_count);
}

base::WeakPtr<WebContentsAccessibilityBase>
WebContentsAccessibilityBase::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetChildIdsForTesting(JNIEnv* env,
                                                    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return nullptr;
  }
  std::vector<int> child_ids;
  for (const auto& child : node->PlatformChildren()) {
    const auto& android_node =
        static_cast<const BrowserAccessibilityAndroid&>(child);
    child_ids.push_back(android_node.GetUniqueId());
  }
  return base::android::ToJavaIntArray(env, child_ids);
}

// TODO(crbug.com/485227837): Rename experiment's methods
ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetChildIdsForExperiment(JNIEnv* env,
                                                       int32_t unique_id) {
  return GetChildIdsForTesting(env, unique_id);
}

jint WebContentsAccessibilityBase::GetParentIdForTesting(  // IN-TEST
    JNIEnv* env,
    int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return ui::kAXAndroidInvalidViewId;
  }

  ui::BrowserAccessibility* parent = node->PlatformGetParent();
  if (!parent) {
    return ui::kAXAndroidInvalidViewId;
  }

  return static_cast<BrowserAccessibilityAndroid*>(parent)->GetUniqueId();
}

ScopedJavaLocalRef<jintArray>
WebContentsAccessibilityBase::GetLabeledByNodeIdsForTesting(JNIEnv* env,
                                                            int32_t unique_id) {
  BrowserAccessibilityAndroid* node = GetAXFromUniqueID(unique_id);
  if (!node) {
    return nullptr;
  }
  return base::android::ToJavaIntArray(env, node->GetLabelledByAndroidIds());
}

static int64_t JNI_WebContentsAccessibilityImpl_InitWithAXTree(
    JNIEnv* env,
    ui::AXTreeUpdate* ax_tree) {
  return reinterpret_cast<intptr_t>(new WebContentsAccessibilityBase(ax_tree));
}

static int64_t JNI_WebContentsAccessibilityImpl_Init(
    JNIEnv* env,
    JavaRef<JWebContents> jweb_contents) {
  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);
  // TODO(crbug.com/584572674): CHECK-exclusion:  Convert to a CHECK once we are
  // confident it won't be triggered.
  CHECK(web_contents, base::NotFatalUntil::M163);

  return reinterpret_cast<intptr_t>(
      new WebContentsAccessibilityBase(web_contents));
}

}  // namespace content

DEFINE_JNI(AccessibilityNodeInfoBuilder)
DEFINE_JNI(AccessibilityNodeInfoUtils)
DEFINE_JNI(FakeAndroidCache)
DEFINE_JNI(WebContentsAccessibilityImpl)
