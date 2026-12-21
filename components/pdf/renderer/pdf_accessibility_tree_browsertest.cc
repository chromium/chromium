// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_tree.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "build/build_config.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/common/content_switches.h"
#include "content/public/renderer/render_accessibility.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/test/render_view_test.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "pdf/accessibility_structs.h"
#include "pdf/page_character_index.h"
#include "pdf/pdf_accessibility_action_handler.h"
#include "pdf/pdf_accessibility_image_fetcher.h"
#include "pdf/pdf_features.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom-shared.h"
#include "third_party/blink/public/mojom/render_accessibility.mojom.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/web/web_ax_context.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_plugin_container.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/public/web/web_view.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_event_generator.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_data.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/strings/grit/auto_image_annotation_strings.h"
#include "v8/include/v8-object.h"

namespace pdf {

namespace {

constexpr size_t kCharsPerWord = 15;

// Colors are in ARGB format (0xAARRGGBB).
constexpr uint32_t kBlack = 0xFF000000;
constexpr uint32_t kRed = 0xFFFF0000;

constexpr float kHeadingFontSize = 24.0f;
constexpr float kBodyFontSize = 10.0f;

constexpr int kNormalFontWeight = 400;
constexpr int kSemiBoldFontWeight = 600;
constexpr int kBoldFontWeight = 700;

constexpr char kRegularFontName[] = "Helvetica-Regular";
constexpr char kBoldFontName[] = "Helvetica-Bold";

// Body text string exceeding `kSparsePageCharCountThreshold` (250 characters)
// so that synthetic pages with smaller header, footer, or footnote runs are not
// treated as sparse pages.
constexpr char kLongBodyText[] =
    "I've done it all for her "
    "Put up each wall for her "
    "All the plans I laid "
    "All the options weighed "
    "Every price I paid for her "
    "I went to war for her "
    "Braved a foreign shore for her "
    "Bottled up the guilt, then I went full tilt "
    "Rivaled Vanderbilt for her "
    "Daisy "
    "You fight and return "
    "Only to learn that you have lost her";

const chrome_pdf::AccessibilityCharInfo kDummyCharsData[] = {
    {'H', 12}, {'e', 6},  {'l', 5},  {'l', 4},  {'o', 8},  {',', 4},
    {' ', 4},  {'w', 12}, {'o', 6},  {'r', 6},  {'l', 4},  {'d', 9},
    {'!', 4},  {' ', 0},  {' ', 0},  {'G', 16}, {'o', 12}, {'o', 12},
    {'d', 12}, {'b', 10}, {'y', 12}, {'e', 12}, {',', 4},  {' ', 6},
    {'w', 16}, {'o', 12}, {'r', 8},  {'l', 4},  {'d', 12}, {'!', 2},
};

constexpr char kChromiumTestUrl[] = "www.cs.chromium.org";

// Returns a style with only the font weight set to a normal weight.
chrome_pdf::AccessibilityTextStyleInfo CreateNormalStyle() {
  chrome_pdf::AccessibilityTextStyleInfo style;
  style.font_weight = kNormalFontWeight;
  return style;
}

// Returns a style with only the font weight set to a bold weight.
chrome_pdf::AccessibilityTextStyleInfo CreateBoldStyle() {
  chrome_pdf::AccessibilityTextStyleInfo style;
  style.font_weight = kBoldFontWeight;
  return style;
}

chrome_pdf::AccessibilityTextRunInfo FirstTextRun() {
  return {/*start_index=*/0,
          /*len=*/kCharsPerWord, gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

chrome_pdf::AccessibilityTextRunInfo SecondTextRun() {
  return {/*start_index=*/kCharsPerWord,
          /*len=*/kCharsPerWord, gfx::RectF(28.0f, 117.0f, 152.0f, 19.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

chrome_pdf::AccessibilityTextRunInfo FirstRunMultiLine() {
  return {/*start_index=*/0,
          /*len=*/7, gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

chrome_pdf::AccessibilityTextRunInfo SecondRunMultiLine() {
  return {/*start_index=*/7,
          /*len=*/8, gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

chrome_pdf::AccessibilityTextRunInfo ThirdRunMultiLine() {
  return {/*start_index=*/15,
          /*len=*/9, gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

chrome_pdf::AccessibilityTextRunInfo FourthRunMultiLine() {
  return {/*start_index=*/24,
          /*len=*/6, gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f),
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextStyleInfo()};
}

using testing::Matches;
using testing::PrintToString;
using testing::UnorderedElementsAre;

// `MATCHER_P2` is copied from ui/accessibility/ax_event_generator_unittest.cc.
MATCHER_P2(HasEventAtNode,
           expected_event_type,
           expected_node_id,
           std::string(negation ? "does not have" : "has") + " " +
               PrintToString(expected_event_type) + " on " +
               PrintToString(expected_node_id)) {
  const auto& event = arg;
  return Matches(expected_event_type)(event.event_params->event) &&
         Matches(expected_node_id)(event.node_id);
}

void CompareRect(const gfx::RectF& expected_rect,
                 const gfx::RectF& actual_rect) {
  EXPECT_FLOAT_EQ(expected_rect.x(), actual_rect.x());
  EXPECT_FLOAT_EQ(expected_rect.y(), actual_rect.y());
  EXPECT_FLOAT_EQ(expected_rect.size().height(), actual_rect.size().height());
  EXPECT_FLOAT_EQ(expected_rect.size().width(), actual_rect.size().width());
}

constexpr uint32_t MakeARGB(unsigned int a,
                            unsigned int r,
                            unsigned int g,
                            unsigned int b) {
  return (a << 24) | (r << 16) | (g << 8) | b;
}

void CheckRootAndStatusNodes(const ui::AXNode* root_node,
                             size_t num_child,
                             bool is_pdf_ocr_test,
                             bool is_ocr_completed,
                             bool create_empty_ocr_results) {
  ASSERT_NE(nullptr, root_node);
  EXPECT_EQ(ax::mojom::Role::kPdfRoot, root_node->GetRole());

  // There should be `num_child` + 1 (the status wrapper node).
  ASSERT_EQ(num_child + 1u, root_node->GetChildCount());

  const ui::AXNode* status_wrapper = root_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_wrapper);
  EXPECT_EQ(ax::mojom::Role::kBanner, status_wrapper->GetRole());
  ASSERT_EQ(1u, status_wrapper->GetChildCount());

  const ui::AXNode* status_node = status_wrapper->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_node);
  EXPECT_EQ(ax::mojom::Role::kStatus, status_node->GetRole());

  if (!is_pdf_ocr_test) {
    return;
  }
  // Following are test steps needed for PDF OCR.
  if (is_ocr_completed) {
    // Note that the string below must be synced with `IDS_PDF_OCR_NO_RESULT`.
    constexpr char kPdfOcrNoResult[] =
        "This PDF is inaccessible. No text extracted";
    // Note that the string below must be synced with `IDS_PDF_OCR_COMPLETED`.
    constexpr char kPdfOcrCompleted[] =
        "This PDF is inaccessible. Text extracted, powered by Google AI";
    ASSERT_EQ(
        create_empty_ocr_results ? kPdfOcrNoResult : kPdfOcrCompleted,
        status_node->GetStringAttribute(ax::mojom::StringAttribute::kName));
  } else {
    // Note that the string below must be synced with
    // `IDS_PDF_OCR_FEATURE_ALERT`.
    constexpr char kPdfOcrFeatureAlert[] =
        "This PDF is inaccessible. Couldn't download text extraction files. "
        "Please try again later.";
    ASSERT_EQ(kPdfOcrFeatureAlert, status_node->GetStringAttribute(
                                       ax::mojom::StringAttribute::kName));
  }
}

void CheckParagraph(const ui::AXNode* node, std::string_view expected_text) {
  ASSERT_NE(nullptr, node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, node->GetRole());
  EXPECT_TRUE(
      node->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, node->GetChildCount());
  const ui::AXNode* static_text = node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(expected_text,
            static_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

void CheckImageParagraph(const ui::AXNode* node,
                         std::string_view expected_name) {
  ASSERT_NE(nullptr, node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, node->GetRole());
  EXPECT_TRUE(
      node->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, node->GetChildCount());
  const ui::AXNode* image = node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, image);
  EXPECT_EQ(ax::mojom::Role::kImage, image->GetRole());
  EXPECT_EQ(expected_name,
            image->GetStringAttribute(ax::mojom::StringAttribute::kName));
  CompareRect(node->data().relative_bounds.bounds,
              image->data().relative_bounds.bounds);
}

void CheckListMarker(const ui::AXNode* marker,
                     std::string_view expected_marker_name) {
  ASSERT_NE(nullptr, marker);
  EXPECT_EQ(ax::mojom::Role::kListMarker, marker->GetRole());
  EXPECT_EQ("::marker",
            marker->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_EQ(expected_marker_name,
            marker->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(0u, marker->GetChildCount());
  EXPECT_FALSE(marker->data().relative_bounds.bounds.IsEmpty());
}

void CheckListItem(const ui::AXNode* item,
                   std::string_view expected_text,
                   std::string_view expected_marker_name = "• ") {
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(ax::mojom::Role::kListItem, item->GetRole());
  EXPECT_EQ("li",
            item->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(
      item->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(2u, item->GetChildCount());

  CheckListMarker(item->GetChildAtIndex(0u), expected_marker_name);

  const ui::AXNode* item_static_text = item->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, item_static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, item_static_text->GetRole());
  EXPECT_EQ(expected_text, item_static_text->GetStringAttribute(
                               ax::mojom::StringAttribute::kName));
  ASSERT_GE(item_static_text->GetChildCount(), 1u);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox,
            item_static_text->GetChildAtIndex(0u)->GetRole());
}

const ui::AXNode* CheckListItemWithNestedList(
    const ui::AXNode* item,
    std::string_view expected_text,
    std::string_view expected_marker_name = "• ",
    std::string_view expected_nested_tag = "ul") {
  if (!item) {
    ADD_FAILURE();
    return nullptr;
  }
  EXPECT_EQ(ax::mojom::Role::kListItem, item->GetRole());
  EXPECT_EQ("li",
            item->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(
      item->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  if (item->GetChildCount() != 3u) {
    ADD_FAILURE() << "Expected 3 children, got " << item->GetChildCount();
    return nullptr;
  }

  // The child count check above guarantees non-null children.
  CheckListMarker(item->GetChildAtIndex(0u), expected_marker_name);

  const ui::AXNode* item_static_text = item->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, item_static_text->GetRole());
  EXPECT_EQ(expected_text, item_static_text->GetStringAttribute(
                               ax::mojom::StringAttribute::kName));
  if (item_static_text->GetChildCount() == 0u) {
    ADD_FAILURE() << "Expected static text to have inline text boxes";
    return nullptr;
  }
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox,
            item_static_text->GetChildAtIndex(0u)->GetRole());

  const ui::AXNode* nested_list = item->GetChildAtIndex(2u);
  if (nested_list->GetRole() != ax::mojom::Role::kList) {
    ADD_FAILURE() << "Expected third child to be a nested list";
    return nullptr;
  }
  EXPECT_EQ(expected_nested_tag, nested_list->GetStringAttribute(
                                     ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(nested_list->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  return nested_list;
}

void CheckOrderedList(
    const ui::AXNode* list,
    base::span<const std::string_view> expected_items,
    base::span<const std::string_view> expected_marker_names) {
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  EXPECT_EQ("ol",
            list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(
      list->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(expected_items.size(), list->GetChildCount());
  ASSERT_EQ(expected_items.size(), expected_marker_names.size());

  for (size_t i = 0; i < expected_items.size(); ++i) {
    CheckListItem(list->GetChildAtIndex(i), expected_items[i],
                  expected_marker_names[i]);
  }
}

void CheckUnorderedList(
    const ui::AXNode* list,
    base::span<const std::string_view> expected_items,
    base::span<const std::string_view> expected_marker_names) {
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  EXPECT_EQ("ul",
            list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(
      list->GetBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(expected_items.size(), list->GetChildCount());
  ASSERT_EQ(expected_items.size(), expected_marker_names.size());

  for (size_t i = 0; i < expected_items.size(); ++i) {
    CheckListItem(list->GetChildAtIndex(i), expected_items[i],
                  expected_marker_names[i]);
  }
}

void CheckUnorderedList(const ui::AXNode* list,
                        base::span<const std::string_view> expected_items,
                        std::string_view expected_marker_name = "• ") {
  std::vector<std::string_view> marker_names(expected_items.size(),
                                             expected_marker_name);
  CheckUnorderedList(list, expected_items, marker_names);
}

// This class overrides PdfAccessibilityActionHandler to record received
// action data when tests make an accessibility action call.
class TestPdfAccessibilityActionHandler
    : public chrome_pdf::PdfAccessibilityActionHandler {
 public:
  TestPdfAccessibilityActionHandler() = default;
  ~TestPdfAccessibilityActionHandler() override = default;

  using BlockHighlight =
      std::pair<chrome_pdf::PageCharacterIndex, chrome_pdf::PageCharacterIndex>;

  // chrome_pdf::PdfAccessibilityActionHandler:
  void EnableAccessibility() override { ++enable_count_; }
  void HandleAccessibilityAction(
      const chrome_pdf::AccessibilityActionData& action_data) override {
    received_action_data_ = action_data;
  }
  void LoadOrReloadAccessibility() override { ++load_or_reload_count_; }
  void SetBlockHighlight(const chrome_pdf::PageCharacterIndex& start,
                         const chrome_pdf::PageCharacterIndex& end) override {
    received_block_highlight_ = std::make_pair(start, end);
  }
  void ClearBlockHighlight() override { ++clear_block_highlight_count_; }

  chrome_pdf::AccessibilityActionData received_action_data() {
    return received_action_data_;
  }
  int enable_count() const { return enable_count_; }
  int load_or_reload_count() const { return load_or_reload_count_; }
  const std::optional<BlockHighlight>& received_block_highlight() const {
    return received_block_highlight_;
  }
  void reset_received_block_highlight() { received_block_highlight_.reset(); }
  int clear_block_highlight_count() const {
    return clear_block_highlight_count_;
  }

 private:
  chrome_pdf::AccessibilityActionData received_action_data_;
  int enable_count_ = 0;
  int load_or_reload_count_ = 0;
  std::optional<BlockHighlight> received_block_highlight_;
  int clear_block_highlight_count_ = 0;
};

class TestPdfAccessibilityImageFetcher
    : public chrome_pdf::PdfAccessibilityImageFetcher {
 public:
  TestPdfAccessibilityImageFetcher() = default;
  ~TestPdfAccessibilityImageFetcher() override = default;

  // chrome_pdf::PdfAccessibilityImageFetcher:
  SkBitmap GetImageBitmap(uint32_t page_index,
                          int32_t page_object_index,
                          uint32_t max_image_dimension) override {
    received_image_info_ =
        PdfAccessibilityTree::ImageInfo{page_index, page_object_index};
    received_max_image_dimension_ = max_image_dimension;
    return image_bitmap_;
  }

  void set_image_bitmap(const SkBitmap& bitmap) { image_bitmap_ = bitmap; }

  std::optional<PdfAccessibilityTree::ImageInfo> received_image_info() const {
    return received_image_info_;
  }

  std::optional<uint32_t> received_max_image_dimension() const {
    return received_max_image_dimension_;
  }

 private:
  SkBitmap image_bitmap_;
  std::optional<PdfAccessibilityTree::ImageInfo> received_image_info_;
  std::optional<uint32_t> received_max_image_dimension_;
};

struct ImagePosition {
  int32_t page_index;
  int32_t page_object_index;
};

// Waits for tasks posted to the thread's task runner to complete.
void WaitForThreadTasks() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

const ui::AXNode* GetImageNode(const ui::AXNode* root,
                               size_t page_index,
                               size_t image_index) {
  // Child 0 of `root` is the banner node; pages start at index 1.
  if (!root || page_index + 1 >= root->GetChildCount()) {
    return nullptr;
  }
  const ui::AXNode* page_node = root->GetChildAtIndex(page_index + 1);
  if (!page_node || page_node->GetChildCount() == 0u) {
    return nullptr;
  }
  const ui::AXNode* para_node = page_node->GetChildAtIndex(0u);
  if (!para_node || image_index >= para_node->GetChildCount()) {
    return nullptr;
  }
  return para_node->GetChildAtIndex(image_index);
}

class TestPdfAccessibilityTree : public PdfAccessibilityTree {
 public:
  TestPdfAccessibilityTree(
      content::RenderFrame* render_frame,
      chrome_pdf::PdfAccessibilityActionHandler* action_handler,
      chrome_pdf::PdfAccessibilityImageFetcher* image_fetcher)
      : PdfAccessibilityTree(render_frame,
                             action_handler,
                             image_fetcher,
                             /*plugin_container=*/nullptr) {
    ForcePluginAXObjectForTesting(blink::WebAXObject::FromWebNode(
        render_frame->GetWebFrame()->GetDocument().Body()));
  }

  ~TestPdfAccessibilityTree() override = default;
  TestPdfAccessibilityTree(const TestPdfAccessibilityTree&) = delete;
  TestPdfAccessibilityTree& operator=(const TestPdfAccessibilityTree&) = delete;
};

struct CustomCharData {
  std::vector<chrome_pdf::AccessibilityCharInfo> chars;
  std::vector<uint32_t> char_counts;
};

CustomCharData MakeCharVector(const std::vector<std::string>& words) {
  CustomCharData data;
  data.char_counts.reserve(words.size());
  for (const auto& word : words) {
    uint32_t run_len = 0;
    for (size_t i = 0; i < word.size(); ++i) {
      base_icu::UChar32 code_point;
      CHECK(base::ReadUnicodeCharacter(word, &i, &code_point))
          << "word is not valid UTF-8: " << word;
      chrome_pdf::AccessibilityCharInfo char_info;
      char_info.unicode_character = code_point;
      char_info.char_width = 10.0f;
      data.chars.push_back(char_info);
      ++run_len;
    }
    data.char_counts.push_back(run_len);
  }
  return data;
}

// Row and column boundaries of the grid tables in the grid table tests.
constexpr float kGridTableRowBoundaries[] = {50.0f, 80.0f, 110.0f};
constexpr float kGridTableColumnBoundaries[] = {50.0f, 100.0f, 150.0f};

// Returns full-span ruling line segments for a grid with the given column
// (`xs`) and row (`ys`) boundaries.
std::vector<chrome_pdf::AccessibilityLineSegment> CreateGridLineSegments(
    base::span<const float> xs,
    base::span<const float> ys) {
  std::vector<chrome_pdf::AccessibilityLineSegment> segments;
  segments.reserve(xs.size() + ys.size());
  for (float y : ys) {
    segments.push_back({gfx::PointF(xs.front(), y), gfx::PointF(xs.back(), y)});
  }
  for (float x : xs) {
    segments.push_back({gfx::PointF(x, ys.front()), gfx::PointF(x, ys.back())});
  }
  return segments;
}

// Appends a "1. Long item" line at `y` to `words` and `bounds`, followed by
// enough wrapped lines to run past the 15-line ordered-list lookahead limit, so
// the marker isn't confirmed as a list. Returns the y-coordinate of the next
// line.
float AppendUnconfirmedOrderedItem(std::vector<std::string>& words,
                                   std::vector<gfx::RectF>& bounds,
                                   float y) {
  constexpr float kLineSpacing = 14.0f;
  words.push_back("1. Long item");
  bounds.emplace_back(55.0f, y, 100.0f, 12.0f);
  for (size_t i = 0; i < 16; ++i) {
    y += kLineSpacing;
    words.push_back("wrapped line");
    bounds.emplace_back(55.0f, y, 100.0f, 12.0f);
  }
  return y + kLineSpacing;
}

// Checks that `cell` holds a single unwrapped `kStaticText` child with
// `expected_text`.
void CheckPlainCell(const ui::AXNode* cell, std::string_view expected_text) {
  ASSERT_NE(nullptr, cell);
  EXPECT_EQ(ax::mojom::Role::kCell, cell->GetRole());
  ASSERT_EQ(1u, cell->GetChildCount());
  const ui::AXNode* static_text = cell->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(expected_text,
            static_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

// Checks that `table` is a grid table whose cells hold `expected_cells`, row by
// row, starting at child `first_row_child_index`. Each non-empty cell holds one
// static text node with that text. An empty string means the cell has no
// children.
void CheckGridTableRows(
    const ui::AXNode* table,
    const std::vector<std::vector<std::string_view>>& expected_cells,
    size_t first_row_child_index) {
  ASSERT_NE(nullptr, table);
  ASSERT_FALSE(expected_cells.empty());
  EXPECT_EQ(ax::mojom::Role::kTable, table->GetRole());
  EXPECT_EQ("table",
            table->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_EQ(static_cast<int>(expected_cells.size()),
            table->GetTableDomRowCount());
  EXPECT_EQ(static_cast<int>(expected_cells[0].size()),
            table->GetTableDomColCount());
  ASSERT_EQ(first_row_child_index + expected_cells.size(),
            table->GetChildCount());

  for (size_t row_index = 0; row_index < expected_cells.size(); ++row_index) {
    const std::vector<std::string_view>& expected_row =
        expected_cells[row_index];
    const ui::AXNode* row =
        table->GetChildAtIndex(first_row_child_index + row_index);
    ASSERT_NE(nullptr, row);
    EXPECT_EQ(ax::mojom::Role::kRow, row->GetRole());
    EXPECT_EQ("tr",
              row->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
    EXPECT_EQ(static_cast<int>(row_index), row->GetTableRowRowIndex());
    ASSERT_EQ(expected_row.size(), row->GetChildCount());

    for (size_t column_index = 0; column_index < expected_row.size();
         ++column_index) {
      const ui::AXNode* cell = row->GetChildAtIndex(column_index);
      ASSERT_NE(nullptr, cell);
      EXPECT_EQ(ax::mojom::Role::kCell, cell->GetRole());
      EXPECT_EQ("td",
                cell->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
      EXPECT_EQ(static_cast<int>(row_index), cell->GetTableCellDomRowIndex());
      EXPECT_EQ(static_cast<int>(column_index),
                cell->GetTableCellDomColIndex());
      EXPECT_EQ(1, cell->GetTableCellDomRowSpan());
      EXPECT_EQ(1, cell->GetTableCellDomColSpan());

      if (expected_row[column_index].empty()) {
        EXPECT_EQ(0u, cell->GetChildCount());
        continue;
      }
      CheckPlainCell(cell, expected_row[column_index]);
    }
  }
}

// Checks that `table` is a grid table with no caption whose cells hold
// `expected_cells`. See `CheckGridTableRows()`.
void CheckGridTable(
    const ui::AXNode* table,
    const std::vector<std::vector<std::string_view>>& expected_cells) {
  CheckGridTableRows(table, expected_cells, /*first_row_child_index=*/0u);
}

// Checks that `table` is a grid table whose first child is a caption with
// `expected_caption` as its text, followed by rows holding `expected_cells`.
// See `CheckGridTableRows()`.
void CheckGridTableWithCaption(
    const ui::AXNode* table,
    std::string_view expected_caption,
    const std::vector<std::vector<std::string_view>>& expected_cells) {
  ASSERT_NE(nullptr, table);
  const ui::AXNode* caption = table->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, caption);
  EXPECT_EQ(ax::mojom::Role::kCaption, caption->GetRole());
  EXPECT_EQ("caption",
            caption->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_FALSE(
      caption->HasIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ(caption, table->GetTableCaption());
  EXPECT_EQ(expected_caption, caption->GetTextContentUTF8());
  CheckGridTableRows(table, expected_cells, /*first_row_child_index=*/1u);
}

// Checks that `cell` holds one static text node per entry in `expected`, with
// matching text and text position, and links consecutive nodes on the same
// line.
void CheckSameLineCellRuns(
    const ui::AXNode* cell,
    const std::vector<std::pair<std::string_view, ax::mojom::TextPosition>>&
        expected) {
  ASSERT_NE(nullptr, cell);
  EXPECT_EQ(ax::mojom::Role::kCell, cell->GetRole());
  ASSERT_EQ(expected.size(), cell->GetChildCount());
  for (size_t i = 0; i < expected.size(); ++i) {
    const ui::AXNode* text = cell->GetChildAtIndex(i);
    ASSERT_NE(nullptr, text);
    EXPECT_EQ(ax::mojom::Role::kStaticText, text->GetRole());
    EXPECT_EQ(expected[i].first,
              text->GetStringAttribute(ax::mojom::StringAttribute::kName));
    EXPECT_EQ(expected[i].second, text->data().GetTextPosition());
    ASSERT_EQ(1u, text->GetChildCount());
    if (i > 0) {
      const ui::AXNode* prev_box =
          cell->GetChildAtIndex(i - 1)->GetChildAtIndex(0u);
      const ui::AXNode* box = text->GetChildAtIndex(0u);
      EXPECT_EQ(box->id(), prev_box->GetIntAttribute(
                               ax::mojom::IntAttribute::kNextOnLineId));
      EXPECT_EQ(
          prev_box->id(),
          box->GetIntAttribute(ax::mojom::IntAttribute::kPreviousOnLineId));
    }
  }
}

class FakeRenderAccessibilityHost final
    : public blink::mojom::RenderAccessibilityHost {
 public:
  explicit FakeRenderAccessibilityHost(
      const blink::BrowserInterfaceBrokerProxy& broker)
      : broker_(broker) {
    broker_->SetBinderForTesting(
        blink::mojom::RenderAccessibilityHost::Name_,
        base::BindRepeating(&FakeRenderAccessibilityHost::Bind,
                            base::Unretained(this)));
  }
  ~FakeRenderAccessibilityHost() override {
    broker_->SetBinderForTesting(blink::mojom::RenderAccessibilityHost::Name_,
                                 {});
  }

  void HandleAXEvents(const ui::AXUpdatesAndEvents& updates_and_events,
                      const ui::AXLocationAndScrollUpdates&,
                      uint32_t,
                      HandleAXEventsCallback callback) override {
    for (const ui::AXTreeUpdate& update : updates_and_events.updates) {
      for (const ui::AXNodeData& node : update.nodes) {
        if (node.role == ax::mojom::Role::kPdfRoot) {
          saw_pdf_root_ = true;
        }
      }
    }
    std::move(callback).Run();
  }
  void HandleAXLocationChanges(const ui::AXLocationAndScrollUpdates&,
                               uint32_t) override {}

  bool saw_pdf_root() const { return saw_pdf_root_; }
  void reset_saw_pdf_root() { saw_pdf_root_ = false; }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::RenderAccessibilityHost>(
                       std::move(handle)));
  }
  bool saw_pdf_root_ = false;
  raw_ref<const blink::BrowserInterfaceBrokerProxy> broker_;
  mojo::ReceiverSet<blink::mojom::RenderAccessibilityHost> receivers_;
};

class TestWebPluginContainer final : public blink::WebPluginContainer {
 public:
  explicit TestWebPluginContainer(blink::WebElement element)
      : element_(std::move(element)) {}
  ~TestWebPluginContainer() = default;

  blink::WebElement GetElement() override { return element_; }
  blink::WebDocument GetDocument() override { return element_.GetDocument(); }
  void DispatchProgressEvent(const blink::WebString&,
                             bool,
                             uint64_t,
                             uint64_t,
                             const blink::WebString&) override {}
  void EnqueueMessageEvent(const blink::WebDOMMessageEvent&) override {}
  void Invalidate() override {}
  void ScheduleAnimation() override {}
  void ReportGeometry() override {}
  v8::Local<v8::Object> V8ObjectForElement() override { return {}; }
  void LoadFrameRequest(const blink::WebURLRequest&,
                        const blink::WebString&) override {}
  bool IsRectTopmost(const gfx::Rect&) override { return false; }
  void RequestTouchEventType(TouchEventRequestType) override {}
  void SetWantsWheelEvents(bool) override {}
  gfx::Point RootFrameToLocalPoint(const gfx::Point&) override { return {}; }
  gfx::Point LocalToRootFramePoint(const gfx::Point&) override { return {}; }
  blink::WebPlugin* Plugin() override { return nullptr; }
  void SetPlugin(blink::WebPlugin*) override {}
  void UsePluginAsFindHandler() override {}
  void ReportFindInPageMatchCount(int, int, bool) override {}
  void ReportFindInPageSelection(int, int, bool) override {}
  float PageScaleFactor() override { return 1.0f; }
  float LayoutZoomFactor() override { return 1.0f; }
  void SetCcLayer(cc::Layer*) override {}
  void RequestFullscreen() override {}
  bool IsFullscreenElement() const override { return false; }
  void CancelFullscreen() override {}
  bool WasTargetForLastMouseEvent() override { return false; }
  bool IsMouseLocked() override { return false; }
  bool LockMouse(bool) override { return false; }
  void UnlockMouse() override {}

 private:
  blink::WebElement element_;
};

constexpr char kPdfIframeHtml[] =
    "<iframe id='pdf_frame' srcdoc=\"<div id='plugin'>p</div>\"></iframe>";
constexpr char kHiddenWrapPluginHtml[] =
    "<div id='wrap' style='content-visibility: hidden'>"
    "<div id='plugin'>p</div></div>";
constexpr char kHiddenEmbedHtml[] =
    "<embed id='hidden_embed' type='application/pdf' style='display:none'>";

// Returns the cell at (`row_index`, `column_index`) of a captionless `table`,
// or nullptr on a bounds failure.
const ui::AXNode* GetGridTableCell(const ui::AXNode* table,
                                   size_t row_index,
                                   size_t column_index) {
  if (!table || row_index >= table->GetChildCount()) {
    ADD_FAILURE() << "Missing table row " << row_index;
    return nullptr;
  }
  const ui::AXNode* row = table->GetChildAtIndex(row_index);
  if (!row || column_index >= row->GetChildCount()) {
    ADD_FAILURE() << "Missing table cell (" << row_index << ", " << column_index
                  << ")";
    return nullptr;
  }
  return row->GetChildAtIndex(column_index);
}

}  // namespace

class PdfAccessibilityTreeTest : public content::RenderViewTest {
 public:
  PdfAccessibilityTreeTest() = default;
  PdfAccessibilityTreeTest(const PdfAccessibilityTreeTest&) = delete;
  PdfAccessibilityTreeTest& operator=(const PdfAccessibilityTreeTest&) = delete;
  ~PdfAccessibilityTreeTest() override = default;

  void SetUp() override {
    content::RenderViewTest::SetUp();

    fake_ax_host_.emplace(GetMainRenderFrame()->GetBrowserInterfaceBroker());

    base::FilePath pak_dir;
    base::PathService::Get(base::DIR_ASSETS, &pak_dir);
    base::FilePath pak_file =
        pak_dir.Append(FILE_PATH_LITERAL("components_tests_resources.pak"));
    ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
        pak_file, ui::kScaleFactorNone);

    viewport_info_.zoom = 1.0;
    viewport_info_.scale = 1.0;
    viewport_info_.scroll = gfx::Point(0, 0);
    viewport_info_.offset = gfx::Point(0, 0);
    page_info_.page_index = 0u;
    page_info_.text_run_count = 0u;
    page_info_.char_count = 0u;
    page_info_.bounds = gfx::Rect(0, 0, 1, 1);
  }

  void TearDown() override {
    // Ensure we clean up the PDF accessibility tree before the page closes
    // since we directly set a plugin container.
    if (!IsSkipped() && pdf_accessibility_tree_) {
      pdf_accessibility_tree_->ForcePluginAXObjectForTesting(
          blink::WebAXObject());
    }
    fake_ax_host_.reset();
    content::RenderViewTest::TearDown();
  }

  void CreatePdfAccessibilityTree() {
    content::RenderFrame* render_frame = GetMainRenderFrame();
    render_frame->SetAccessibilityModeForTest(ui::kAXModeComplete);
    ASSERT_TRUE(render_frame->GetRenderAccessibility());

    pdf_accessibility_tree_ = std::make_unique<TestPdfAccessibilityTree>(
        render_frame, &action_handler_, &image_fetcher_);
    WaitForThreadTasks();
  }

  // Advance time clock in order for tasks posted with delay to run. Then, wait
  // for the delayed tasks posted to the thread's task runner to complete.
  void WaitForThreadDelayedTasks() {
    // `kDelay` must be synced with `kDelayBeforeRemovingStatusNode` in
    // pdf_accessibility_tree.cc.
    constexpr base::TimeDelta kDelay = base::Seconds(1);
    task_environment_.AdvanceClock(kDelay);
    task_environment_.RunUntilIdle();
  }

  [[nodiscard]] testing::AssertionResult DrainPostLayoutCallbacks(
      const blink::WebDocument& document) {
    if (document.IsNull()) {
      return testing::AssertionFailure() << "Document is null";
    }
    if (!blink::WebAXObject::IsLayoutClean(document)) {
      return testing::AssertionFailure() << "Document layout is not clean";
    }
    if (blink::WebAXObject::IsDirty(document)) {
      return testing::AssertionFailure() << "Document AX is dirty";
    }
    base::test::TestFuture<void> future;
    blink::WebAXObject::RunAfterLayoutClean(document, future.GetCallback(),
                                            /*allow_unthrottle=*/false);
    // Drain ready tasks in bounded turns without hanging forever if the
    // callback was dropped (e.g. missing active AXObjectCache) or stayed parked
    // on dirty/throttled state.
    for (int i = 0; i < 4 && !future.IsReady(); ++i) {
      WaitForThreadTasks();
    }
    if (!future.IsReady()) {
      return testing::AssertionFailure()
             << "Post-layout callback was dropped or stayed parked";
    }
    return testing::AssertionSuccess();
  }

  [[nodiscard]] testing::AssertionResult PumpLayoutAndAX(
      blink::WebAXContext* ax_context,
      const blink::WebDocument& document) {
    if (!ax_context || !ax_context->HasActiveDocument()) {
      return testing::AssertionFailure()
             << "ax_context is null or has no active document";
    }
    // RenderViewTest has no compositor BeginFrame driver, so re-pump layout
    // and AX if queued Blink tasks (e.g. HTMLPlugInElement or DisplayLock
    // updates) dirty the tree again before draining post-layout callbacks.
    bool clean = false;
    for (int pass = 0; pass < 4; ++pass) {
      GetWebFrameWidget()->UpdateAllLifecyclePhases(
          blink::DocumentUpdateReason::kTest);
      ax_context->UpdateAXForAllDocuments();
      // Flush any posted serialization-observer notifications and async Blink
      // tasks before draining Blink's FIFO callback queue.
      WaitForThreadTasks();
      if (blink::WebAXObject::IsLayoutClean(document) &&
          !blink::WebAXObject::IsDirty(document)) {
        clean = true;
        break;
      }
    }
    if (!clean) {
      return testing::AssertionFailure()
             << "Document stayed dirty after PumpLayoutAndAX()";
    }
    if (features::IsAccessibilityAsyncActionsEnabled()) {
      return DrainPostLayoutCallbacks(document);
    }
    WaitForThreadTasks();
    return testing::AssertionSuccess();
  }

  struct FrameAXEnv {
    raw_ptr<content::RenderFrame> render_frame = nullptr;
    blink::WebDocument doc;
    std::unique_ptr<blink::WebAXContext> ax_context;
  };

  FrameAXEnv InitFrameWithAX(content::RenderFrame* render_frame,
                             blink::WebLocalFrame* web_frame) {
    render_frame->SetAccessibilityModeForTest(ui::kAXModeComplete);
    blink::WebDocument doc = web_frame->GetDocument();
    auto ax_context =
        std::make_unique<blink::WebAXContext>(doc, ui::kAXModeComplete);
    EXPECT_TRUE(PumpLayoutAndAX(ax_context.get(), doc));
    return {render_frame, doc, std::move(ax_context)};
  }

  FrameAXEnv LoadMainFrameWithAX(std::string_view html) {
    LoadHTML(html);
    return InitFrameWithAX(GetMainRenderFrame(), GetMainFrame());
  }

  FrameAXEnv LoadChildIframeWithAX(std::string_view html) {
    LoadHTML(html);
    blink::WebFrame* first_child = GetMainFrame()->FirstChild();
    CHECK(first_child);
    blink::WebLocalFrame* child = first_child->ToWebLocalFrame();
    CHECK(child);
    return InitFrameWithAX(content::RenderFrame::FromWebFrame(child), child);
  }

  [[nodiscard]] testing::AssertionResult PumpLayoutAndAX(
      const FrameAXEnv& env) {
    return PumpLayoutAndAX(env.ax_context.get(), env.doc);
  }

  void EnsureSinglePageData() {
    if (text_runs_.empty()) {
      text_runs_.emplace_back(FirstTextRun());
      text_runs_.emplace_back(SecondTextRun());
      chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                    std::end(kDummyCharsData));
      page_info_.text_run_count = text_runs_.size();
      page_info_.char_count = chars_.size();
    }
    page_count_ = 1;
    page_info_.page_index = 0;
  }

  void PopulateSinglePageAndSend(PdfAccessibilityTree* tree) {
    EnsureSinglePageData();
    tree->SetAccessibilityDocInfo(CreateAccessibilityDocInfo());
    tree->SetAccessibilityViewportInfo(viewport_info_);
    tree->SetAccessibilityPageInfo(page_info_, text_runs_, chars_,
                                   page_objects_);
  }

 protected:
  // Set up accessibility tree for testing heuristics, using a set of font
  // sizes. The number of text runs created is equal to the size of
  // `font_sizes`.
  void SetUpHeuristicAccessibilityTree(const std::vector<float>& font_sizes) {
    SetUpHeuristicAccessibilityTreeDetailed(font_sizes, /*styles=*/{},
                                            /*custom_chars=*/{},
                                            /*bounds=*/{});
  }

  // Detailed setup for heuristics tests that require customizing text runs
  // beyond font sizes, including styles, character contents, and layout bounds.
  // - `styles`: If specified, the style of the text run element at index i
  //   will be customized using `styles[i]`. `styles` does not need to have the
  //   same size as `font_sizes`; if it has fewer elements, only the first few
  //   runs will have custom styles.
  // - `custom_chars`: If specified, custom character data to populate
  //   the page text.
  // - `bounds`: If specified, layout bounds for the text runs. Like
  //   `styles`, it can have fewer elements than `font_sizes`.
  // - `char_counts`: If specified, the number of characters in the text run at
  //   index i. Defaults to `kCharsPerWord` per run. Use this to give runs
  //   different weights when the amount of text per run matters.
  // - `directions`: If specified, the text direction of the run at index i.
  void SetUpHeuristicAccessibilityTreeDetailed(
      const std::vector<float>& font_sizes,
      const std::vector<chrome_pdf::AccessibilityTextStyleInfo>& styles,
      const CustomCharData& custom_chars,
      const std::vector<gfx::RectF>& bounds = {},
      const std::vector<uint32_t>& char_counts = {},
      const std::vector<chrome_pdf::AccessibilityTextDirection>& directions =
          {}) {
    CreatePdfAccessibilityTree();
    CHECK(text_runs_.empty());
    for (size_t i = 0; i < font_sizes.size(); ++i) {
      chrome_pdf::AccessibilityTextRunInfo run =
          (i % 2 == 0) ? FirstTextRun() : SecondTextRun();
      run.style.font_size = font_sizes[i];
      if (i < styles.size()) {
        run.style.font_name = styles[i].font_name;
        run.style.font_weight = styles[i].font_weight;
        run.style.is_italic = styles[i].is_italic;
        run.style.fill_color = styles[i].fill_color;
        run.style.render_mode = styles[i].render_mode;
      }
      if (i < bounds.size()) {
        run.bounds = bounds[i];
      } else {
        // `FirstTextRun()` and `SecondTextRun()` set `x`, `width`, and
        // `height`, but their `y` coordinates (189 and 117) alternate
        // bottom-to-top. Place default runs top-to-bottom so band sorting
        // preserves their order.
        run.bounds.set_y(100.0f + i * 30.0f);
      }
      if (i < char_counts.size()) {
        run.len = char_counts[i];
      } else if (i < custom_chars.char_counts.size()) {
        run.len = custom_chars.char_counts[i];
      }
      if (i < directions.size()) {
        run.direction = directions[i];
      }
      text_runs_.push_back(run);
    }

    CHECK(chars_.empty());
    if (custom_chars.chars.empty()) {
      size_t total_chars = 0;
      for (const chrome_pdf::AccessibilityTextRunInfo& run : text_runs_) {
        total_chars += run.len;
      }
      while (chars_.size() < total_chars) {
        std::ranges::copy(kDummyCharsData, std::back_inserter(chars_));
      }
      chars_.resize(total_chars);
    } else {
      // `custom_chars` fixes the size of the character array, so per run
      // lengths must stay at the default that `MakeCharVector()` produces.
      CHECK(char_counts.empty())
          << "custom_chars and char_counts cannot both be specified";
      chars_ = custom_chars.chars;
    }

    page_info_.text_run_count = text_runs_.size();
    page_info_.char_count = chars_.size();
    pdf_accessibility_tree_->SetAccessibilityDocInfo(
        CreateAccessibilityDocInfo());
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);

    pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                      chars_, page_objects_);
    WaitForThreadTasks();
    // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
    WaitForThreadDelayedTasks();
  }

  // Sets up a heuristic tree with uniform 12pt normal-styled text runs and
  // returns the page node (or nullptr if not created).
  const ui::AXNode* SetUpUniformHeuristicPage(
      const std::vector<std::string>& words,
      const std::vector<gfx::RectF>& bounds,
      const std::vector<chrome_pdf::AccessibilityTextDirection>& directions =
          {},
      const std::vector<chrome_pdf::AccessibilityTextStyleInfo>& styles = {}) {
    const std::vector<float> font_sizes(words.size(), 12.0f);
    const std::vector<chrome_pdf::AccessibilityTextStyleInfo> actual_styles =
        styles.empty() ? std::vector<chrome_pdf::AccessibilityTextStyleInfo>(
                             words.size(), CreateNormalStyle())
                       : styles;
    SetUpHeuristicAccessibilityTreeDetailed(font_sizes, actual_styles,
                                            MakeCharVector(words), bounds,
                                            /*char_counts=*/{}, directions);
    const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
    if (!pdf_root || pdf_root->GetChildCount() <= 1u) {
      return nullptr;
    }
    return pdf_root->GetChildAtIndex(1u);
  }

  void ExpectOrderedListEndsBeforeIndentedParagraph(float item_two_end_width) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {::features::kPdfAccessibilityHeuristicEnhancements},
        {chrome_pdf::features::kPdfTags});

    const ui::AXNode* page = SetUpUniformHeuristicPage(
        {"1. Item one start", "Item one end", "2. Item two start",
         "Item two end", "Indented paragraph start", "Paragraph continuation"},
        {
            gfx::RectF(30.0f, 20.0f, 150.0f, 12.0f),
            gfx::RectF(30.0f, 35.0f, 60.0f, 12.0f),
            gfx::RectF(30.0f, 50.0f, 150.0f, 12.0f),
            gfx::RectF(30.0f, 65.0f, item_two_end_width, 12.0f),
            gfx::RectF(70.0f, 80.0f, 110.0f, 12.0f),
            gfx::RectF(30.0f, 95.0f, 150.0f, 12.0f),
        });
    ASSERT_NE(nullptr, page);
    ASSERT_EQ(2u, page->GetChildCount());

    CheckOrderedList(
        page->GetChildAtIndex(0u),
        {"Item one startItem one end", "Item two startItem two end"},
        {"1. ", "2. "});
    CheckParagraph(page->GetChildAtIndex(1u),
                   "Indented paragraph startParagraph continuation");
  }

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> CreateAccessibilityDocInfo()
      const {
    auto doc_info = std::make_unique<chrome_pdf::AccessibilityDocInfo>();
    doc_info->page_count = page_count_;
    doc_info->is_tagged = false;
    doc_info->text_accessible = true;
    doc_info->text_copyable = true;
    return doc_info;
  }

  // Creates the tree for a PDF with `page_count` pages, without adding any
  // pages.
  void CreateTreeWithPageCount(uint32_t page_count, bool is_tagged) {
    page_count_ = page_count;
    CreatePdfAccessibilityTree();
    std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
        CreateAccessibilityDocInfo();
    doc_info->is_tagged = is_tagged;
    pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  }

  chrome_pdf::AccessibilityImageInfo CreateMockInaccessibleImage() {
    chrome_pdf::AccessibilityImageInfo image;
    image.alt_text = "";
    image.bounds = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
    image.page_object_index = 0;
    return image;
  }

  // Populates the accessibility tree with one page per entry in
  // `pages_of_images` and waits for the tree to finish unserializing.
  void SetUpPagesWithImages(
      const std::vector<std::vector<chrome_pdf::AccessibilityImageInfo>>&
          pages_of_images) {
    page_count_ = pages_of_images.size();
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
    pdf_accessibility_tree_->SetAccessibilityDocInfo(
        CreateAccessibilityDocInfo());
    for (size_t i = 0; i < pages_of_images.size(); ++i) {
      page_info_.page_index = i;
      page_objects_.images = pages_of_images[i];
      pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                        chars_, page_objects_);
    }
    WaitForThreadTasks();
    WaitForThreadDelayedTasks();
  }

  // Builds a tagged tree whose only page child is a `tag_type` element holding
  // every run in `text_runs_`. Returns that node, or nullptr if the tree did
  // not come out as expected.
  ui::AXNode* SetUpAccessibilityTreeForStyleSplitting(
      chrome_pdf::PdfTagType tag_type = chrome_pdf::PdfTagType::kP,
      ax::mojom::Role expected_role = ax::mojom::Role::kParagraph) {
    auto doc_structure_root =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

    auto page_structure =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    page_structure->type = chrome_pdf::PdfTagType::kPart;

    auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    para->type = tag_type;
    for (auto& run : text_runs_) {
      para->associated_text_runs_if_available.push_back(&run);
    }

    page_structure->children.push_back(std::move(para));
    doc_structure_root->children.push_back(std::move(page_structure));

    std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
        CreateAccessibilityDocInfo();
    doc_info->is_tagged = true;
    doc_info->structure_tree_root = std::move(doc_structure_root);

    pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
    pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                      chars_, page_objects_);
    WaitForThreadTasks();
    WaitForThreadDelayedTasks();

    ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
    if (!root_node || root_node->GetChildCount() <= 1u) {
      return nullptr;
    }
    ui::AXNode* page_node = root_node->GetChildAtIndex(1);
    if (!page_node || page_node->GetChildCount() != 1u) {
      return nullptr;
    }
    ui::AXNode* container_node = page_node->GetChildAtIndex(0);
    if (!container_node || container_node->GetRole() != expected_role) {
      return nullptr;
    }
    return container_node;
  }

  void SetUpStyleSplittingTestRunsAndChars() {
    // Define three runs that are all on the same line so they get merged into a
    // single paragraph block node, but have style transitions.
    chrome_pdf::AccessibilityTextRunInfo run1;
    run1.start_index = 0;
    run1.len = 5;
    run1.style = CreateNormalStyle();
    run1.style.font_name = "Arial";
    run1.style.is_italic = false;
    run1.bounds = gfx::RectF(0.0f, 0.0f, 50.0f, 10.0f);

    chrome_pdf::AccessibilityTextRunInfo run2;
    run2.start_index = 5;
    run2.len = 5;
    run2.style = CreateBoldStyle();
    run2.style.font_name = "Arial";
    run2.style.is_italic = false;
    run2.bounds = gfx::RectF(50.0f, 0.0f, 50.0f, 10.0f);

    chrome_pdf::AccessibilityTextRunInfo run3;
    run3.start_index = 10;
    run3.len = 5;
    run3.style = CreateNormalStyle();
    run3.style.font_name = "Arial";
    run3.style.is_italic = false;
    run3.bounds = gfx::RectF(100.0f, 0.0f, 50.0f, 10.0f);

    text_runs_ = {run1, run2, run3};

    // 15 dummy characters.
    for (int i = 0; i < 15; ++i) {
      chrome_pdf::AccessibilityCharInfo char_info;
      char_info.unicode_character = 'a' + i;
      char_info.char_width = 10.0f;
      chars_.push_back(char_info);
    }

    page_info_.text_run_count = text_runs_.size();
    page_info_.char_count = chars_.size();
  }

  void SetUpLanguageSplittingTestRunsAndChars() {
    // Define three runs on the same line with identical styles so they get
    // merged into a single paragraph block node, with language transitions.
    chrome_pdf::AccessibilityTextRunInfo run1;
    run1.start_index = 0;
    run1.len = 5;
    run1.bounds = gfx::RectF(0.0f, 0.0f, 50.0f, 10.0f);
    run1.style = CreateNormalStyle();
    run1.style.font_name = "Arial";
    run1.style.is_italic = false;
    run1.language = "en";

    chrome_pdf::AccessibilityTextRunInfo run2;
    run2.start_index = 5;
    run2.len = 5;
    run2.bounds = gfx::RectF(50.0f, 0.0f, 50.0f, 10.0f);
    run2.style = run1.style;
    run2.language = "fr";

    chrome_pdf::AccessibilityTextRunInfo run3;
    run3.start_index = 10;
    run3.len = 5;
    run3.bounds = gfx::RectF(100.0f, 0.0f, 50.0f, 10.0f);
    run3.style = run1.style;
    run3.language = "en";

    text_runs_ = {run1, run2, run3};

    // 15 dummy characters.
    for (int i = 0; i < 15; ++i) {
      chrome_pdf::AccessibilityCharInfo char_info;
      char_info.unicode_character = 'a' + i;
      char_info.char_width = 10.0f;
      chars_.push_back(char_info);
    }

    page_info_.text_run_count = text_runs_.size();
    page_info_.char_count = chars_.size();
  }

  chrome_pdf::AccessibilityViewportInfo viewport_info_;
  uint32_t page_count_ = 1u;
  chrome_pdf::AccessibilityPageInfo page_info_;
  std::vector<chrome_pdf::AccessibilityTextRunInfo> text_runs_;
  std::vector<chrome_pdf::AccessibilityCharInfo> chars_;
  chrome_pdf::AccessibilityPageObjects page_objects_;
  std::optional<FakeRenderAccessibilityHost> fake_ax_host_;
  std::unique_ptr<TestPdfAccessibilityTree> pdf_accessibility_tree_;
  TestPdfAccessibilityActionHandler action_handler_;
  TestPdfAccessibilityImageFetcher image_fetcher_;
};

TEST_F(PdfAccessibilityTreeTest, TestEmptyPDFPage) {
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  EXPECT_EQ(ax::mojom::Role::kPdfRoot,
            pdf_accessibility_tree_->GetRoot()->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, TreeDataLoadedOnceAllPagesAreAdded) {
  page_count_ = 2;
  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  WaitForThreadTasks();

  // Each check presets `loaded` to the opposite value, so that it verifies that
  // GetTreeData() sets it.
  ui::AXTreeData tree_data;
  tree_data.loaded = true;
  ASSERT_TRUE(pdf_accessibility_tree_->GetTreeData(&tree_data));
  EXPECT_FALSE(tree_data.loaded);

  page_info_.page_index = 0;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  tree_data.loaded = true;
  ASSERT_TRUE(pdf_accessibility_tree_->GetTreeData(&tree_data));
  EXPECT_FALSE(tree_data.loaded);

  page_info_.page_index = 1;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  tree_data.loaded = false;
  ASSERT_TRUE(pdf_accessibility_tree_->GetTreeData(&tree_data));
  EXPECT_TRUE(tree_data.loaded);
}

TEST_F(PdfAccessibilityTreeTest, TestAccessibilityDisabledDuringPDFLoad) {
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  WaitForThreadTasks();

  // Disable accessibility while the PDF is loading, make sure this
  // doesn't crash.
  GetMainRenderFrame()->SetAccessibilityModeForTest(ui::AXMode());

  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();
  pdf_accessibility_tree_->ForcePluginAXObjectForTesting(blink::WebAXObject());
}

TEST_F(PdfAccessibilityTreeTest, TestPdfAccessibilityTreeReload) {
  CreatePdfAccessibilityTree();

  // Make the accessibility tree with a portrait page and then remake with a
  // landscape page.
  gfx::RectF page_bounds = gfx::RectF(1, 2);
  for (size_t i = 1; i <= 2; ++i) {
    if (i == 2) {
      page_bounds.Transpose();
    }

    page_info_.bounds = gfx::ToEnclosingRect(page_bounds);
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
    pdf_accessibility_tree_->SetAccessibilityDocInfo(
        CreateAccessibilityDocInfo());
    pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                      chars_, page_objects_);
    WaitForThreadTasks();
    // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
    WaitForThreadDelayedTasks();

    ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
    ASSERT_TRUE(root_node);
    EXPECT_EQ(ax::mojom::Role::kPdfRoot, root_node->GetRole());

    // There should be two nodes; the status node (wrapper) and one page node.
    ASSERT_EQ(2u, root_node->GetChildCount());

    ui::AXNode* page_node = root_node->GetChildAtIndex(1);
    ASSERT_TRUE(page_node);
    EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
    EXPECT_EQ(page_bounds, page_node->data().relative_bounds.bounds);
  }
}

TEST_F(PdfAccessibilityTreeTest, TestPdfAccessibilityTreeCreation) {
  static const char kTestAltText[] = "Alternate text for image";

  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f);
    link.url = kChromiumTestUrl;
    link.text_range.index = 0;
    link.text_range.count = 1;
    link.index_in_page = 0;
    page_objects_.links.push_back(std::move(link));
  }

  {
    chrome_pdf::AccessibilityImageInfo image;
    image.bounds = gfx::RectF(8.0f, 9.0f, 2.0f, 1.0f);
    image.alt_text = kTestAltText;
    image.text_run_index = 2;
    page_objects_.images.push_back(std::move(image));
  }

  {
    chrome_pdf::AccessibilityImageInfo image;
    image.bounds = gfx::RectF(11.0f, 14.0f, 5.0f, 8.0f);
    image.text_run_index = 2;
    page_objects_.images.push_back(std::move(image));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  /*
   * Expected tree structure
   * Document
   * ++ Region
   * ++++ Paragraph
   * ++++++ Link
   * ++++ Paragraph
   * ++++++ Static Text
   * ++++++ Image
   * ++++++ Image
   */

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  ASSERT_EQ(2u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_TRUE(paragraph_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* link_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(link_node);
  EXPECT_EQ(kChromiumTestUrl,
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kUrl));
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  EXPECT_EQ(gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f),
            link_node->data().relative_bounds.bounds);
  ASSERT_EQ(1u, link_node->GetChildCount());

  paragraph_node = page_node->GetChildAtIndex(1);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_TRUE(paragraph_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(3u, paragraph_node->GetChildCount());

  ui::AXNode* static_text_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  ASSERT_EQ(1u, static_text_node->GetChildCount());

  ui::AXNode* image_node = paragraph_node->GetChildAtIndex(1);
  ASSERT_TRUE(image_node);
  EXPECT_EQ(ax::mojom::Role::kImage, image_node->GetRole());
  EXPECT_EQ(gfx::RectF(8.0f, 9.0f, 2.0f, 1.0f),
            image_node->data().relative_bounds.bounds);
  EXPECT_EQ(kTestAltText,
            image_node->GetStringAttribute(ax::mojom::StringAttribute::kName));

  image_node = paragraph_node->GetChildAtIndex(2);
  ASSERT_TRUE(image_node);
  EXPECT_EQ(ax::mojom::Role::kImage, image_node->GetRole());
  EXPECT_EQ(gfx::RectF(11.0f, 14.0f, 5.0f, 8.0f),
            image_node->data().relative_bounds.bounds);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_AX_UNLABELED_IMAGE_ROLE_DESCRIPTION),
            image_node->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicStyleSplittingEnabled) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(1u, page_node->GetChildCount());  // One paragraph.

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  // When enabled, style splits create 3 static text nodes.
  ASSERT_EQ(3u, paragraph_node->GetChildCount());

  ui::AXNode* child1 = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child1->GetRole());
  EXPECT_EQ("abcde",
            child1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  ui::AXNode* child2 = paragraph_node->GetChildAtIndex(1);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child2->GetRole());
  EXPECT_EQ("fghij",
            child2->GetStringAttribute(ax::mojom::StringAttribute::kName));
  // Verify the bold text style and font weight attribute are added to the
  // static text node.
  EXPECT_TRUE(child2->data().HasTextStyle(ax::mojom::TextStyle::kBold));
  EXPECT_FLOAT_EQ(700.0f, child2->data().GetFloatAttribute(
                              ax::mojom::FloatAttribute::kFontWeight));

  ui::AXNode* child3 = paragraph_node->GetChildAtIndex(2);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child3->GetRole());
  EXPECT_EQ("klmno",
            child3->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicStyleSplittingDisabled) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  // When disabled, legacy path merges all runs into a single static text node.
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* child = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child->GetRole());
  EXPECT_EQ("abcdefghijklmno",
            child->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicLanguageSplittingEnabled) {
  SetUpLanguageSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  // Because the paragraph contains multiple languages, the language attribute
  // is placed on the individual static text nodes rather than the paragraph.
  EXPECT_FALSE(paragraph_node->HasStringAttribute(
      ax::mojom::StringAttribute::kLanguage));
  // Language transitions create 3 static text nodes.
  ASSERT_EQ(3u, paragraph_node->GetChildCount());

  ui::AXNode* child1 = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child1->GetRole());
  EXPECT_EQ("abcde",
            child1->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("en",
            child1->GetStringAttribute(ax::mojom::StringAttribute::kLanguage));

  ui::AXNode* child2 = paragraph_node->GetChildAtIndex(1);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child2->GetRole());
  EXPECT_EQ("fghij",
            child2->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("fr",
            child2->GetStringAttribute(ax::mojom::StringAttribute::kLanguage));

  ui::AXNode* child3 = paragraph_node->GetChildAtIndex(2);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child3->GetRole());
  EXPECT_EQ("klmno",
            child3->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("en",
            child3->GetStringAttribute(ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBlockLanguageUniformVsMixedWithDocFallback) {
  SetUpLanguageSplittingTestRunsAndChars();
  // First two runs are on line 1 ("fr" then "", where "" should inherit the
  // document language "en" rather than the first run's "fr").
  // Third run is on line 2 after a paragraph break, with uniform language "es".
  text_runs_[0].language = "fr";
  text_runs_[1].language = "";
  text_runs_[2].language = "es";
  text_runs_[2].bounds = gfx::RectF(0.0f, 50.0f, 50.0f, 10.0f);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->language = "en";
  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(2u, page_node->GetChildCount());

  // Mixed-language paragraph: `kLanguage` is only on `child1`, so `child2`
  // inherits the document language ("en") instead of `child1`'s "fr".
  ui::AXNode* mixed_para = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(mixed_para);
  EXPECT_FALSE(
      mixed_para->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
  ASSERT_EQ(2u, mixed_para->GetChildCount());

  ui::AXNode* mixed_child1 = mixed_para->GetChildAtIndex(0);
  EXPECT_EQ("fr", mixed_child1->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));
  EXPECT_EQ("fr", mixed_child1->GetLanguage());

  ui::AXNode* mixed_child2 = mixed_para->GetChildAtIndex(1);
  EXPECT_FALSE(
      mixed_child2->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
  EXPECT_EQ("en", mixed_child2->GetLanguage());

  // Uniform-language paragraph: `kLanguage` stays on the paragraph node and is
  // not duplicated on its static text child.
  ui::AXNode* uniform_para = page_node->GetChildAtIndex(1);
  ASSERT_TRUE(uniform_para);
  EXPECT_EQ("es", uniform_para->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));
  ASSERT_EQ(1u, uniform_para->GetChildCount());

  ui::AXNode* uniform_child = uniform_para->GetChildAtIndex(0);
  EXPECT_FALSE(
      uniform_child->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
  EXPECT_EQ("es", uniform_child->GetLanguage());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicLanguageSplittingInHeading) {
  SetUpLanguageSplittingTestRunsAndChars();
  // Make the first two runs a large heading on line 1 ("en" then "fr"), and the
  // third run smaller body text on line 2 so the first block is classified as a
  // heading.
  text_runs_[0].style.font_size = 24.0f;
  text_runs_[0].bounds = gfx::RectF(0.0f, 0.0f, 50.0f, 24.0f);

  text_runs_[1].style.font_size = 24.0f;
  text_runs_[1].bounds = gfx::RectF(55.0f, 0.0f, 50.0f, 24.0f);

  text_runs_[2].style.font_size = 10.0f;
  text_runs_[2].bounds = gfx::RectF(0.0f, 50.0f, 150.0f, 10.0f);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(2u, page_node->GetChildCount());

  ui::AXNode* heading_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(heading_node);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading_node->GetRole());
  EXPECT_FALSE(
      heading_node->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
  ASSERT_EQ(2u, heading_node->GetChildCount());

  ui::AXNode* heading_child1 = heading_node->GetChildAtIndex(0);
  EXPECT_EQ("abcde", heading_child1->GetStringAttribute(
                         ax::mojom::StringAttribute::kName));
  EXPECT_EQ("en", heading_child1->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));

  ui::AXNode* heading_child2 = heading_node->GetChildAtIndex(1);
  EXPECT_EQ("fghij", heading_child2->GetStringAttribute(
                         ax::mojom::StringAttribute::kName));
  EXPECT_EQ("fr", heading_child2->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(1);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_EQ("en", paragraph_node->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicLanguageSplittingDisabled) {
  SetUpLanguageSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_FALSE(paragraph_node->HasStringAttribute(
      ax::mojom::StringAttribute::kLanguage));
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* child = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child->GetRole());
  EXPECT_EQ("abcdefghijklmno",
            child->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_FALSE(
      child->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest, HeadingsDetectedByHeuristic) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndDisableFeature(chrome_pdf::features::kPdfTags);

  SetUpHeuristicAccessibilityTree(/*font_sizes=*/{16.0f, 8.0f, 8.0f, 8.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  const ui::AXNode* heuristic_heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heuristic_heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heuristic_heading->GetRole());
  EXPECT_EQ(2, heuristic_heading->GetIntAttribute(
                   ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h2", heuristic_heading->GetStringAttribute(
                      ax::mojom::StringAttribute::kHtmlTag));

  const ui::AXNode* paragraph1 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, paragraph1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph1->GetRole());

  const ui::AXNode* paragraph2 = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, paragraph2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph2->GetRole());

  const ui::AXNode* paragraph3 = page->GetChildAtIndex(3u);
  ASSERT_NE(nullptr, paragraph3);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph3->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, MultipleHeadingsDetectedByHeuristic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 5 runs: 2 heading candidates, 3 body candidates to establish small median
  // (10.0f)
  SetUpHeuristicAccessibilityTree({24.0f, 10.0f, 18.0f, 10.0f, 10.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // size 24.0f: maps to level 1 (H1)
  const ui::AXNode* heading1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading1);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading1->GetRole());
  EXPECT_EQ(1, heading1->GetIntAttribute(
                   ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h1",
            heading1->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_EQ("Hello, world!",
            heading1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  // size 10.0f: Paragraph
  const ui::AXNode* paragraph1 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, paragraph1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph1->GetRole());

  // size 18.0f: H2
  const ui::AXNode* heading2 = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, heading2);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading2->GetRole());
  EXPECT_EQ(2, heading2->GetIntAttribute(
                   ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h2",
            heading2->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_EQ("Hello, world!",
            heading2->GetStringAttribute(ax::mojom::StringAttribute::kName));

  // size 10.0f: Paragraph
  for (size_t i = 3; i < 5; ++i) {
    const ui::AXNode* para = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, para);
    EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingIsNamedFromItsContents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  SetUpHeuristicAccessibilityTree({24.0f, 10.0f, 10.0f, 10.0f, 10.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  ASSERT_EQ(ax::mojom::Role::kHeading, heading->GetRole());

  // The text run carries trailing spaces for glyph positioning. They belong in
  // the static text, but would only add trailing silence to the announced name.
  ASSERT_EQ(1u, heading->GetChildCount());
  const ui::AXNode* heading_text = heading->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading_text);
  ASSERT_EQ(ax::mojom::Role::kStaticText, heading_text->GetRole());
  EXPECT_EQ("Hello, world!  ", heading_text->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));

  EXPECT_EQ("Hello, world!",
            heading->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(ax::mojom::NameFrom::kContents, heading->data().GetNameFrom());

  // `kParagraph` prohibits `nameFrom`, so paragraphs keep their text solely on
  // their static text children.
  for (size_t i = 1; i < page->GetChildCount(); ++i) {
    const ui::AXNode* paragraph = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, paragraph);
    ASSERT_EQ(ax::mojom::Role::kParagraph, paragraph->GetRole());
    EXPECT_FALSE(
        paragraph->HasStringAttribute(ax::mojom::StringAttribute::kName));
  }
}

// A heading's name must cover every text run in the block, not just the first.
TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingNameSpansAllTextRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The first two runs share a line, so they form a single heading block. The
  // rest sit on their own lines and establish a 10.0f median font size.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{24.0f, 24.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      /*styles=*/{},
      MakeCharVector({"Chapter", "One", "body", "body", "body", "body"}),
      /*bounds=*/
      {gfx::RectF(0.0f, 0.0f, 50.0f, 24.0f),
       gfx::RectF(60.0f, 0.0f, 50.0f, 24.0f),
       gfx::RectF(0.0f, 60.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 90.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 120.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 150.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  ASSERT_EQ(ax::mojom::Role::kHeading, heading->GetRole());

  // Both runs live in one static text node with an inline text box each.
  ASSERT_EQ(1u, heading->GetChildCount());
  const ui::AXNode* heading_text = heading->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading_text);
  ASSERT_EQ(2u, heading_text->GetChildCount());

  // `MakeCharVector()` pads each word out to a fixed run length, so the name
  // keeps the interior padding and only loses the trailing run of spaces.
  const std::string name =
      heading->GetStringAttribute(ax::mojom::StringAttribute::kName);
  EXPECT_THAT(name, testing::StartsWith("Chapter"));
  EXPECT_THAT(name, testing::EndsWith("One"));
  EXPECT_EQ(ax::mojom::NameFrom::kContents, heading->data().GetNameFrom());
}

// Link text lives under the link node rather than directly under the heading,
// but is still part of the heading's name.
TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingNameIncludesNestedLinkText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(60.0f, 0.0f, 50.0f, 24.0f);
    link.url = kChromiumTestUrl;
    link.text_range.index = 1;
    link.text_range.count = 1;
    link.index_in_page = 0;
    page_objects_.links.push_back(std::move(link));
  }

  // The first three runs share a line, so they form a single heading block
  // with the middle run inside the link. The rest establish a 10.0f median.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{24.0f, 24.0f, 24.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      /*styles=*/{},
      MakeCharVector({"See", "Chapter", "Two", "body", "body", "body", "body"}),
      /*bounds=*/
      {gfx::RectF(0.0f, 0.0f, 50.0f, 24.0f),
       gfx::RectF(60.0f, 0.0f, 50.0f, 24.0f),
       gfx::RectF(120.0f, 0.0f, 50.0f, 24.0f),
       gfx::RectF(0.0f, 60.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 90.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 120.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 150.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  ASSERT_EQ(ax::mojom::Role::kHeading, heading->GetRole());

  ASSERT_EQ(3u, heading->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            heading->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kLink, heading->GetChildAtIndex(1u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            heading->GetChildAtIndex(2u)->GetRole());

  const std::string name =
      heading->GetStringAttribute(ax::mojom::StringAttribute::kName);
  EXPECT_THAT(name, testing::StartsWith("See"));
  EXPECT_THAT(name, testing::HasSubstr("Chapter"));
  EXPECT_THAT(name, testing::EndsWith("Two"));
  EXPECT_EQ(ax::mojom::NameFrom::kContents, heading->data().GetNameFrom());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingUnnamedWhenEnhancementsOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  SetUpHeuristicAccessibilityTree({24.0f, 10.0f, 10.0f, 10.0f, 10.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  ASSERT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  EXPECT_FALSE(heading->HasStringAttribute(ax::mojom::StringAttribute::kName));
}

// A page whose short runs outnumber its body text runs must still resolve a
// median matching the body text, so that body text is not promoted to
// headings. Without character weighting the median would be 6.0f, putting the
// heading threshold at 7.2f and turning every 10.0f body run into a heading.
TEST_F(PdfAccessibilityTreeTest, HeuristicShortRunsDoNotLowerMedianFontSize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 2 body runs of 150 characters at 10.0f, interleaved with 3 single
  // character runs at 6.0f. The 6.0f runs are the numeric majority, but the
  // 10.0f runs hold 300 of the page's 303 characters.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 6.0f, 6.0f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{150, 1, 150, 1, 1});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // The median is 10.0f, so nothing on the page clears the 12.0f heading
  // threshold and the 6.0f runs fall below the median.
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(ax::mojom::Role::kParagraph, node->GetRole());
  }
}

// With the heuristic enhancements disabled the median stays unweighted, so the
// same page keeps its previous behavior of promoting body text to headings.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicDisabledShortRunsStillLowerMedianFontSize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 6.0f, 6.0f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{150, 1, 150, 1, 1});

  // Median 6.0f puts the heading threshold at 7.2f, so the two 150 character
  // runs at 10.0f are wrongly promoted to headings. The single character 6.0f
  // runs stay paragraphs.
  constexpr std::array<ax::mojom::Role, 5> kExpectedRoles = {
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kParagraph};

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(kExpectedRoles.size(), page->GetChildCount());

  for (size_t i = 0; i < kExpectedRoles.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(kExpectedRoles[i], node->GetRole());
  }
}

// On a sparse title/cover page (< 250 chars) where a multi-line title (36.0f)
// has more characters than a subtitle/date line (28.0f), the smaller size is
// chosen as the median so the title runs are promoted to headings.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSparsePageSelectsSmallerFontSizeForTitle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Total chars = 40 + 40 + 15 = 95 (< 250).
  // top1 = {36.0f, 80}, top2 = {28.0f, 15} (>= 10% of 95).
  // Median selects smaller_size (28.0f), putting heading threshold at 33.6f, so
  // the two 36.0f title runs merge into a single heading node followed by the
  // 28.0f paragraph node.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{36.0f, 36.0f, 28.0f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{40, 40, 15});

  constexpr std::array<ax::mojom::Role, 2> kExpectedRoles = {
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph};

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(kExpectedRoles.size(), page->GetChildCount());

  for (size_t i = 0; i < kExpectedRoles.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(kExpectedRoles[i], node->GetRole());
  }
}

// On a text-dense page (>= 250 chars) where a smaller table/footnote font size
// (8.0f) outnumbers main body prose (10.0f), the larger body size is chosen as
// the median so body paragraphs are not misclassified as headings.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicDensePageSelectsLargerBodyFontSizeOverSmallerTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Total chars = 20 + 150 + 75 + 150 + 75 = 470 (>= 250).
  // top1 = {8.0f, 300}, top2 = {10.0f, 150} (>= 0.4 * 300).
  // Since 10.0f is in (8.0f * 1.2, 8.0f * 1.7), median selects 10.0f, so the
  // 10.0f body runs remain paragraphs and only the 16.0f run is a heading.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{16.0f, 8.0f, 10.0f, 8.0f, 10.0f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{20, 150, 75, 150, 75});

  constexpr std::array<ax::mojom::Role, 5> kExpectedRoles = {
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kParagraph, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kParagraph};

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(kExpectedRoles.size(), page->GetChildCount());

  for (size_t i = 0; i < kExpectedRoles.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(kExpectedRoles[i], node->GetRole());
  }
}

// When the most frequent font size is at or below kMinimumFontSize (5.0f), such
// as dense 1.5f table-of-contents leader dots, the larger size is chosen so
// heading detection is not aborted.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSubMinimumFontSizeDoesNotBecomeMedian) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // top1 = {1.5f, 200} (<= kMinimumFontSize), top2 = {10.0f, 100} (>= 0.4 *
  // 200). Because smaller_size <= 5.0f, SelectMedianFontSize returns 10.0f so
  // the 16.0f heading is still found.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{16.0f, 10.0f, 1.5f, 1.5f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{20, 100, 100, 100});

  constexpr std::array<ax::mojom::Role, 4> kExpectedRoles = {
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kParagraph, ax::mojom::Role::kParagraph};

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(kExpectedRoles.size(), page->GetChildCount());

  for (size_t i = 0; i < kExpectedRoles.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(kExpectedRoles[i], node->GetRole());
  }
}

// On a sparse page (< 250 chars), when the second most frequent font size is at
// or below kMinimumFontSize (5.0f), the larger dominant size is kept as the
// median instead of picking the sub-minimum size.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSparsePageSubMinimumSecondFontSizeDoesNotBecomeMedian) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Total chars = 15 + 100 + 20 = 135 (< 250).
  // top1 = {10.0f, 100}, top2 = {4.0f, 20} (>= 10% of 135).
  // Even though sparse pages normally prefer smaller_size (4.0f), 4.0f <= 5.0f
  // so SelectMedianFontSize returns 10.0f and the 16.0f heading is detected.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{16.0f, 10.0f, 4.0f},
      /*styles=*/{}, /*custom_chars=*/{}, /*bounds=*/{},
      /*char_counts=*/{15, 100, 20});

  constexpr std::array<ax::mojom::Role, 3> kExpectedRoles = {
      ax::mojom::Role::kHeading, ax::mojom::Role::kParagraph,
      ax::mojom::Role::kParagraph};

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(kExpectedRoles.size(), page->GetChildCount());

  for (size_t i = 0; i < kExpectedRoles.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "child index " << i);
    const ui::AXNode* node = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, node);
    EXPECT_EQ(kExpectedRoles[i], node->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeadingToBodySizeRatioMetrics) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 5 runs: 2 heading candidates (24.0f and 18.0f), 3 body runs (10.0f).
  // Body baseline (median) = 10.0f.
  // Max ratio = 24.0 / 10.0 = 2.4 -> 240
  // Min ratio = 18.0 / 10.0 = 1.8 -> 180
  SetUpHeuristicAccessibilityTree(
      /*font_sizes=*/{24.0f, 10.0f, 18.0f, 10.0f, 10.0f});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMax", 240, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMin", 180, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicPageRecordsBuildPageTreeTime2) {
  base::HistogramTester histogram_tester;
  base::ScopedMockElapsedTimersForTest mock_elapsed_timers;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  SetUpHeuristicAccessibilityTree(/*font_sizes=*/{12.0f, 12.0f});

  // Microsecond timing histograms drop samples on low-resolution clocks.
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectUniqueSample(
        "Accessibility.PDF.Heuristic.BuildPageTreeTime2",
        base::ScopedMockElapsedTimersForTest::kMockElapsedTime.InMicroseconds(),
        1);
  } else {
    histogram_tester.ExpectTotalCount(
        "Accessibility.PDF.Heuristic.BuildPageTreeTime2", 0);
  }
  histogram_tester.ExpectTotalCount(
      "Accessibility.PDF.Heuristic.BuildPageTreeTime", 0);
}

TEST_F(PdfAccessibilityTreeTest, StructureTreePageSkipsBuildPageTreeTime2) {
  base::HistogramTester histogram_tester;
  SetUpStyleSplittingTestRunsAndChars();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});

  CreatePdfAccessibilityTree();
  ASSERT_NE(nullptr, SetUpAccessibilityTreeForStyleSplitting());

  histogram_tester.ExpectTotalCount(
      "Accessibility.PDF.Heuristic.BuildPageTreeTime2", 0);
}

TEST_F(PdfAccessibilityTreeTest, HeaderFooterNormalizedLocationMetrics) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Page number header with bottom edge at y = 70 (7%).
  // Runs 1-3: Body text.
  // Run 4: Page number footer with top edge at y = 920 (92%).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1", "body1", "body2", "end", "2"}),
      {gfx::RectF(50.0f, 50.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f)});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeaderNormalizedLocation", 7, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.FooterNormalizedLocation", 92, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_FontSize) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo style = CreateNormalStyle();
  style.font_name = kRegularFontName;
  style.fill_color = kBlack;

  // 1 heading candidate (24.0f), 4 body runs (10.0f).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kHeadingFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {style, style, style, style, style},
      MakeCharVector({"Heading", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kFontSize, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_AllUppercase) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo style = CreateNormalStyle();
  style.font_name = kRegularFontName;
  style.fill_color = kBlack;

  // 1 all-caps heading candidate (10.0f), 4 body runs (10.0f).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {style, style, style, style, style},
      MakeCharVector({"ALLCAPS", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kAllUppercase, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_BoldStyle) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  bold_style.font_name = kRegularFontName;
  bold_style.fill_color = kBlack;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = kRegularFontName;
  normal_style.fill_color = kBlack;

  // 1 bold heading candidate (weight 700), 4 normal body runs (weight 400).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {bold_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"BoldHeading", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kBoldStyle, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_SemiBoldWeight) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo semi_bold_style;
  semi_bold_style.font_weight = kSemiBoldFontWeight;
  semi_bold_style.font_name = kRegularFontName;
  semi_bold_style.fill_color = kBlack;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = kRegularFontName;
  normal_style.fill_color = kBlack;

  // 1 semi-bold heading candidate (weight 600), 4 normal body runs (weight
  // 400).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {semi_bold_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"SemiBoldHeading", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kSemiBoldWeight, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_FontName) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo font_name_style;
  font_name_style.font_weight = 0;
  font_name_style.font_name = kBoldFontName;
  font_name_style.fill_color = kBlack;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = kRegularFontName;
  normal_style.fill_color = kBlack;

  // 1 font name heading candidate ("Helvetica-Bold"), 4 normal body runs.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {font_name_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"FontNameHeading", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kFontName, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeadingClassifierMetrics_TextColor) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo text_color_style = CreateNormalStyle();
  text_color_style.font_name = kRegularFontName;
  text_color_style.fill_color = kRed;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = kRegularFontName;
  normal_style.fill_color = kBlack;

  // 1 red heading candidate (kRed), 4 black body runs (kBlack).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize,
                      kBodyFontSize, kBodyFontSize},
      {text_color_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"ColorHeading", "body1", "body2", "body3", "body4"}));

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeadingClassifier",
      HeadingClassifier::kTextColor, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       MultipleHeadingsStartingAtH2DetectedByHeuristic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 5 runs: 2 heading candidates, 3 body candidates to establish small median
  // (10.0f) Largest candidate is 15.0f (< 10.0 * 1.7 = 17.0), so starting
  // heading level is H2.
  SetUpHeuristicAccessibilityTree({15.0f, 10.0f, 12.5f, 10.0f, 10.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // size 15.0f: maps to level 2 (H2)
  const ui::AXNode* heading1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading1);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading1->GetRole());
  EXPECT_EQ(2, heading1->GetIntAttribute(
                   ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h2",
            heading1->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  // size 10.0f: Paragraph
  const ui::AXNode* paragraph1 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, paragraph1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph1->GetRole());

  // size 12.5f: H3
  const ui::AXNode* heading2 = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, heading2);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading2->GetRole());
  EXPECT_EQ(3, heading2->GetIntAttribute(
                   ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h3",
            heading2->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  // size 10.0f: Paragraph
  for (size_t i = 3; i < 5; ++i) {
    const ui::AXNode* para = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, para);
    EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeadingsOfSameLevelMerged) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 5 runs: 2 heading candidates (both level 1), 3 body candidates to establish
  // small median (10.0f)
  SetUpHeuristicAccessibilityTree(
      /*font_sizes=*/{24.0f, 23.5f, 10.0f, 10.0f, 10.0f});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  // sizes 24.0f and 23.5f: sequential same-level H1 headings are merged
  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  EXPECT_EQ(
      1, heading->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h1",
            heading->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  // size 10.0f: Paragraph
  for (size_t i = 1; i < 4; ++i) {
    const ui::AXNode* para = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, para);
    EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBoldHeadingFollowedByNonBoldNewLine) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {bold_style, normal_style, normal_style},
      MakeCharVector({"heading", "body", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // Bold run on its own line: promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      3, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Non-bold run: remains paragraph
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldFollowedByNonBoldSameLineNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // First two runs are on the same line (y = 0.0f), while the third run is on a
  // different line (y = 30.0f).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {bold_style, normal_style, normal_style},
      MakeCharVector({"bold", "normal", "end"}),
      /*bounds=*/
      {gfx::RectF(0.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(60.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 30.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // Since bold run is on same line as normal run, it is not promoted and they
  // are grouped in a single paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldHeadingFollowedByBoldDifferentLines) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "BodyFont";

  chrome_pdf::AccessibilityTextStyleInfo bold_style1 = CreateBoldStyle();
  bold_style1.font_name = "BoldFont1";

  chrome_pdf::AccessibilityTextStyleInfo bold_style2 = CreateBoldStyle();
  bold_style2.font_name = "BoldFont2";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {bold_style1, bold_style2, normal_style},
      MakeCharVector({"bold1", "bold2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Both runs are bold with distinct fonts on separate lines: both promoted to
  // headings.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldSameStyleContinuousTextNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {bold_style, bold_style, bold_style},
      MakeCharVector({"bold1", "bold2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Bold runs sharing the same style at median font size: remains paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBoldRunSmallerThanMedianNotPromoted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // 5 runs: 1 bold run (size 8.0f), 4 normal runs (size 10.0f).
  // Median is 10.0f. Bold run font size 8.0f < median 10.0f.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {bold_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"bold", kLongBodyText, "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // Bold run is smaller than median, so it remains a paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicAllCapsHeadingFollowedByNonAllCapsNewLine) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "BodyFont";

  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  heading_style.font_name = "HeadingFont";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {heading_style, normal_style, normal_style},
      MakeCharVector({"HEADING", "body", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // All-caps run with a distinct style on its own line: promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      3, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Non-all-caps run: remains paragraph
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicAllCapsHeadingSameStyleContinuousText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"HEADING", "body", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // All-caps run sharing the same style with the next line: promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSingleUppercaseLetterNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1A", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // A standalone line with a single uppercase letter should remain a paragraph
  // rather than being promoted to a heading.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSmallCapsHeadingSameLinePromoted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // A larger initial capital followed on the same line by the rest of the
  // all-caps heading, then body text on later lines.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{11.5f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"S", "MALL CAPS HEADING", "body1", "body2", "end"}),
      {gfx::RectF(0.0f, 0.0f, 10.0f, 10.0f),
       gfx::RectF(10.0f, 0.0f, 170.0f, 10.0f),
       gfx::RectF(0.0f, 30.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 60.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 90.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // The single uppercase initial counts as all-caps because the next run on
  // the same line is all-caps, so both runs form one heading.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ("SMALL CAPS HEADING",
            block1->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSingleUppercaseFollowedByNonUppercaseSameLineNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // A sub-threshold table row ("8B" followed by a number on the same line),
  // then body text on later lines.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{11.5f, 11.5f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"8B", "0.0550", "body1", "body2", "end"}),
      {gfx::RectF(0.0f, 0.0f, 20.0f, 10.0f),
       gfx::RectF(30.0f, 0.0f, 60.0f, 10.0f),
       gfx::RectF(0.0f, 30.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 60.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 90.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldLabelFollowedByTextSameLineNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // A median-size bold paragraph starting with a label run ("A.1 ") followed
  // by bold text on the same line, then normal text on the next line.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {bold_style, bold_style, normal_style},
      MakeCharVector({"A.1 ", "Bold paragraph text", "more body text"}),
      {gfx::RectF(0.0f, 0.0f, 40.0f, 10.0f),
       gfx::RectF(40.0f, 0.0f, 190.0f, 10.0f),
       gfx::RectF(0.0f, 30.0f, 140.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicAllCapsFollowedByNonAllCapsSameLineNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // First two runs are on the same line (y = 0.0f), while the third run is on a
  // different line (y = 30.0f).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"HEADING", "normal", "end"}),
      {gfx::RectF(0.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(60.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(0.0f, 30.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Since all-caps run is on same line as normal run, it is not promoted and
  // they are grouped in a single paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicAllCapsHeadingFollowedByAllCapsDifferentLines) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo style1;
  style1.font_name = "Font1";

  chrome_pdf::AccessibilityTextStyleInfo style2;
  style2.font_name = "Font2";

  chrome_pdf::AccessibilityTextStyleInfo body_style;
  body_style.font_name = "BodyFont";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f}, {style1, style2, body_style},
      MakeCharVector({"HEADING1", "HEADING2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Both runs are all-caps with distinct styles on separate lines: both
  // promoted to headings.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicAllCapsRunSmallerThanMedianNotPromoted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // 5 runs: 1 all-caps run (size 8.0f), 4 normal runs (size 10.0f).
  // Median is 10.0f. All-caps run font size 8.0f < median 10.0f.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"CAPS", kLongBodyText, "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // All-caps run is smaller than median, so it remains a paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicStyledHeadingUsesMappedHeadingLevel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // Font sizes (median = 10.0f, heading threshold = 12.0f):
  // - 24.0f: font-size heading (> threshold 12.0f) -> Level 1 (H1)
  // - 16.0f: font-size heading (> threshold 12.0f) -> Level 2 (H2)
  // - 13.0f: font-size heading (> threshold 12.0f) -> Level 3 (H3)
  // - 11.6f (bold): between median & threshold -> Level 4 (H4)
  // - 10.5f (all-caps): between median & threshold -> Level 5 (H5)
  // - 10.0f: median font size body text -> Paragraph
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{24.0f, 16.0f, 13.0f, 11.6f, 10.5f, 10.0f, 10.0f, 10.0f,
                      10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, bold_style, normal_style,
       normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"Title", "Heading2", "Heading3", "bold116", "CAPS105",
                      "body1", "body2", "body3", "body4", "body5", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(6u, page->GetChildCount());

  // First run (24.0f, normal): font-size heading H1
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      1, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Second run (16.0f, normal): font-size heading H2
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
  EXPECT_EQ(
      2, block2->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Third run (13.0f, normal): font-size heading H3
  const ui::AXNode* block3 = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, block3);
  EXPECT_EQ(ax::mojom::Role::kHeading, block3->GetRole());
  EXPECT_EQ(
      3, block3->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Fourth run (11.6f, bold): styled heading mapped to H4
  const ui::AXNode* block4 = page->GetChildAtIndex(3u);
  ASSERT_NE(nullptr, block4);
  EXPECT_EQ(ax::mojom::Role::kHeading, block4->GetRole());
  EXPECT_EQ(
      4, block4->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Fifth run (10.5f, all-caps): styled heading mapped to H5
  const ui::AXNode* block5 = page->GetChildAtIndex(4u);
  ASSERT_NE(nullptr, block5);
  EXPECT_EQ(ax::mojom::Role::kHeading, block5->GetRole());
  EXPECT_EQ(
      5, block5->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Sixth run (10.0f, normal): body text paragraph
  const ui::AXNode* block6 = page->GetChildAtIndex(5u);
  ASSERT_NE(nullptr, block6);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block6->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicStyledHeadingFallbackWhenMappingEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // Small font size (1.33f <= kMinimumFontSize = 5.0f) means median font size
  // is not set (remains 0.0f), and heading_font_size_mapping is empty.
  // A bold text run on its own line should still be promoted as a styled
  // heading, but fallback to kLargestStyledHeadingLevel (3) rather than h0.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{1.33f, 1.33f, 1.33f, 1.33f, 1.33f},
      {bold_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Heading", "body1", "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GE(page->GetChildCount(), 1u);

  // First run (1.33f, bold): styled heading should fallback to level 3 (H3),
  // never level 0 (H0).
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      3, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h3",
            block1->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSmallMedianDoesNotSuppressStyledHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // With font sizes {2.0f, 3.0f, 3.0f, 3.0f, 3.0f}, the median is 3.0f.
  // Because median (3.0f) <= kMinimumFontSize (5.0f), ComputeFontSizes should
  // not set median font size (it remains 0.0f).
  // If median font size were incorrectly set to 3.0f, the bold run at 2.0f
  // would be suppressed by the `font_size < median_font_size` check.
  // With median font size remaining 0.0f, the bold run is not suppressed and is
  // promoted to a styled heading (fallback level 3).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{2.0f, 3.0f, 3.0f, 3.0f, 3.0f},
      {bold_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Heading", "body1", "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // First run (2.0f, bold): promoted to styled heading H3.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      3, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("h3",
            block1->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  // Subsequent runs (3.0f, normal): remain paragraphs.
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicFontSizeHeadingsNotDetectedWhenMedianBelowMinimum) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Font sizes: candidate at 4.0f, body runs at 2.0f (median is 2.0f).
  // Although 4.0f is 2.0x the median (above the 1.2x heading font size ratio),
  // median (2.0f) <= kMinimumFontSize (5.0f) means no heading font size
  // threshold is set. Thus, font-size heading promotion is suppressed.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{4.0f, 2.0f, 2.0f, 2.0f, 2.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Heading", "body1", "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // First run (4.0f, normal): remains a paragraph because font-size heading
  // detection is disabled when median is below the minimum threshold.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());

  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSkipsH2WhenGoingDirectlyBelowHeadingThreshold) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();

  // Font sizes:
  // - 24.0f: font-size heading (> threshold 12.0f) -> Level 1 (H1)
  // - 11.0f (bold): styled heading below threshold (12.0f).
  //   Heading level H2 is skipped because font size drops directly from
  //   above the heading threshold to below, clamping styled headings to start
  //   at H3.
  // - 10.0f: median font size body text -> Paragraph
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{24.0f, 11.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, bold_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Title", "StyledHeading", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // First run (24.0f, normal): font-size heading level 1 (H1)
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  EXPECT_EQ(
      1, block1->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Second run (11.0f, bold): styled heading level 3 (H3). Level 2 is skipped.
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
  EXPECT_EQ(
      3, block2->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));

  // Third run (10.0f, normal): body text paragraph
  const ui::AXNode* block3 = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, block3);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block3->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicTextColorHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo colored_heading_style =
      CreateNormalStyle();
  colored_heading_style.font_name = kRegularFontName;
  colored_heading_style.fill_color = kRed;

  chrome_pdf::AccessibilityTextStyleInfo normal_body_style =
      CreateNormalStyle();
  normal_body_style.font_name = kRegularFontName;
  normal_body_style.fill_color = kBlack;

  // 3 runs: 1 red run (size 10.0f), 2 black body runs (size 10.0f).
  // Body color is `kBlack`. Red run differs from body color, so it is
  // classified as a heading.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{kBodyFontSize, kBodyFontSize, kBodyFontSize},
      {colored_heading_style, normal_body_style, normal_body_style},
      MakeCharVector({"RedHeading", "body text", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // First run (red fill_color): promoted to heading based on kTextColor
  // classifier.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicFontWeightHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo weight_style;
  weight_style.font_weight = 600;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {weight_style, normal_style, normal_style, normal_style},
      MakeCharVector({"WeightHeading", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  // Valid font weight (< 700) run: promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicFontWeightSameStyleContinuousTextNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo valid_weight_style = CreateBoldStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {valid_weight_style, valid_weight_style, valid_weight_style},
      MakeCharVector({"weight1", "weight2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Runs sharing the same font weight style at median font size: remains
  // paragraph.
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block1->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicFontNameHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_name_style;
  bold_name_style.font_weight = 0;
  bold_name_style.font_name = "Helvetica-Bold";

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "Helvetica-Regular";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {bold_name_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"FontNameHeading", "body1", "body2", "body3", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // Run with "Helvetica-Bold" font name and font_weight == 0: promoted to
  // heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  // Normal run: remains paragraph
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block2->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingBreakOnFontNameMismatch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font1 = CreateBoldStyle();
  bold_style_font1.font_name = "Arial";

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font2 = CreateBoldStyle();
  bold_style_font2.font_name = "TimesNewRoman";

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "Arial";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {bold_style_font1, bold_style_font2, normal_style, normal_style,
       normal_style},
      MakeCharVector({"HeadingOne", "HeadingTwo", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // First bold run (Arial): promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  // Second bold run (TimesNewRoman): should break into a separate heading block
  // because font_name differs from run 1.
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
  EXPECT_NE(block1, block2);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicHeadingDoesNotBreakOnFontSubsetPrefixDifference) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font1 = CreateBoldStyle();
  bold_style_font1.font_name = "ABCDEF+Arial";

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font2 = CreateBoldStyle();
  bold_style_font2.font_name = "XYZUVW+Arial";

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "Arial";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{15.0f, 15.0f, 10.0f, 10.0f, 10.0f},
      {bold_style_font1, bold_style_font2, normal_style, normal_style,
       normal_style},
      MakeCharVector({"HeadingOne", "HeadingTwo", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // Two bold runs with the same base font but different subset prefixes are
  // treated as equivalent and merged into a single heading block.
  ASSERT_EQ(4u, page->GetChildCount());

  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());
  ASSERT_EQ(1u, block1->GetChildCount());
  const ui::AXNode* child = block1->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child->GetRole());
  EXPECT_EQ("HeadingOneHeadingTwo",
            child->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicHeadingBreakOnFontSubsetPrefixWithDifferentFont) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font1 = CreateBoldStyle();
  bold_style_font1.font_name = "ABCDEF+Arial";

  chrome_pdf::AccessibilityTextStyleInfo bold_style_font2 = CreateBoldStyle();
  bold_style_font2.font_name = "XYZUVW+TimesNewRoman";

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  normal_style.font_name = "Arial";

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{15.0f, 15.0f, 10.0f, 10.0f, 10.0f},
      {bold_style_font1, bold_style_font2, normal_style, normal_style,
       normal_style},
      MakeCharVector({"HeadingOne", "HeadingTwo", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // Different base fonts break into separate heading blocks even with subset
  // prefixes.
  ASSERT_EQ(5u, page->GetChildCount());

  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
  EXPECT_NE(block1, block2);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBodyTextFontNameChangeDoesNotBreak) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style_font1;
  normal_style_font1.font_name = "Arial";

  chrome_pdf::AccessibilityTextStyleInfo normal_style_font2;
  normal_style_font2.font_name = "TimesNewRoman";

  // Three body text runs on the same line (y = 0.0f) with font_name change.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style_font1, normal_style_font2, normal_style_font1},
      MakeCharVector({"body1", "body2", "body3"}),
      /*bounds=*/
      {gfx::RectF(0.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(60.0f, 0.0f, 50.0f, 10.0f),
       gfx::RectF(120.0f, 0.0f, 50.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // Font name change in body text on the same line should NOT break into
  // multiple blocks.
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingBreakOnItalicStyleMismatch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  bold_style.is_italic = false;

  chrome_pdf::AccessibilityTextStyleInfo bold_italic_style = CreateBoldStyle();
  bold_italic_style.is_italic = true;

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {bold_style, bold_italic_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"BoldHeading", "BoldItalicHeading", "body1", "body2", "end"}));

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  // First heading run (bold): promoted to heading
  const ui::AXNode* block1 = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block1);
  EXPECT_EQ(ax::mojom::Role::kHeading, block1->GetRole());

  // Second heading run (bold italic): breaks into a separate heading block due
  // to italic style mismatch
  const ui::AXNode* block2 = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, block2);
  EXPECT_EQ(ax::mojom::Role::kHeading, block2->GetRole());
  EXPECT_NE(block1, block2);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicMultiPageParagraphNotPromotedToFooterOnLastPageNumberRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The page number margin starts at y = 900, 90% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // A two-line paragraph that starts above the margin at y = 890, with a page
  // number sharing its second line. The block did not start in the margin, so
  // it is not promoted.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"ChapterOne", "SectionTitle", "42"}),
      {gfx::RectF(50.0f, 890.0f, 100.0f, 20.0f),
       gfx::RectF(50.0f, 910.0f, 100.0f, 20.0f),
       gfx::RectF(300.0f, 910.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicMultiPageFooterPromotedOnPageNumberRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The page number margin starts at y = 900, 90% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // The footer text sits at y = 920, below the 950 margin required for text
  // that is not a page number, so it starts out as a paragraph. The page
  // number beside it promotes the line.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"DocumentFooter", "42"}),
      {gfx::RectF(50.0f, 920.0f, 100.0f, 20.0f),
       gfx::RectF(300.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicMultiPageHeaderPromotedOnPageNumberRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The top margin ends at y = 100, 10% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // Runs 0-1: A running head in the top margin, set at body text size. Headers
  // are expected to be smaller than body text, so run 0 starts out as a
  // paragraph and only the page number beside it promotes the line.
  // Runs 2-4: Body text, establishing a median font size of 10.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"RunningHeadText", "42", "BodyTextLineOne",
                      "BodyTextLineTwo", "BodyTextLineThree"}),
      {gfx::RectF(50.0f, 60.0f, 100.0f, 20.0f),
       gfx::RectF(300.0f, 60.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 320.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 340.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* header_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicHeaderContinuedByBodyTextDemotedToParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The top margin ends at y = 100, 10% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // Runs 0-1: A line in the top margin that the page number promotes to a
  // header.
  // Runs 2-4: Body text continuing at the same 20px line spacing, which shows
  // the first line was body content rather than a running head.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"RunningHeadText", "42", "BodyTextLineOne",
                      "BodyTextLineTwo", "BodyTextLineThree"}),
      {gfx::RectF(50.0f, 60.0f, 100.0f, 20.0f),
       gfx::RectF(300.0f, 60.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 80.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 100.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 120.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicMultiPageParagraphNotPromotedToHeaderOnPageNumberRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The top margin ends at y = 100, 10% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // Runs 0-2: A two-line paragraph that grows out of the top margin, reaching
  // y = 110, with a page number sharing its second line. The block no longer
  // sits entirely within the margin, so it is not promoted.
  // Runs 3-5: Body text, establishing a median font size of 10.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"ChapterOne", "SectionTitle", "42", "BodyTextLineOne",
                      "BodyTextLineTwo", "BodyTextLineThree"}),
      {gfx::RectF(50.0f, 70.0f, 100.0f, 20.0f),
       gfx::RectF(50.0f, 90.0f, 100.0f, 20.0f),
       gfx::RectF(300.0f, 80.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 320.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 340.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicWideTextInMarginNotPromotedToFooterOnPageNumberRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The page number margin starts at y = 900, 90% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // The text in the margin is 300px wide, over 30% of the 800px page width, so
  // the page number beside it does not promote the line.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"WideTOCEntryOrFootnoteTextLine", "42"}),
      {gfx::RectF(50.0f, 920.0f, 300.0f, 20.0f),
       gfx::RectF(400.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicWideTextJoinedToFooterDemotesToParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Page 2 of a document, so page-relative y is the document y minus 5000.
  // The page number margin starts at y = 900, 90% of the 1000px page height.
  page_info_.bounds = gfx::Rect(0, 5000, 800, 1000);

  // The page number starts a footer, then 300px of text joins the line. That
  // is over 30% of the 800px page width, so the block is demoted.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"42", "WideBodyTextOrFootnoteLine"}),
      {gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f),
       gfx::RectF(100.0f, 920.0f, 300.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicHeadingInTopMarginNotClassifiedAsHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Bold numbered section heading in the top margin (bottom = 70 <=
  // 100). Classified as kNarrowWithNumber because it contains a digit and is
  // narrow, but not as kPureNumber.
  //
  // Runs 1-3: Normal body text below the top margin with normal line spacing.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {bold_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1. Introduction", "body1", "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 100.0f, 20.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // The heading in the top margin must be classified as a heading, not a
  // section header.
  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kHeading, first_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSectionNumberInTopMarginNotClassifiedAsHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // PDFium splits a numbered section heading at the wide gap between the
  // number and the title, so "1 Introduction" arrives as two runs. Run 0 is
  // therefore a pure number, and it sits in the top margin (bottom = 98 <=
  // 100) because the heading opens the page. It must not be mistaken for a
  // page number: it is set at 14, above the body text median of 10.
  //
  // Runs 2-4: Normal body text below the top margin.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{14.0f, 14.0f, 10.0f, 10.0f, 10.0f},
      {bold_style, bold_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"1", "Introduction", "body text one", "body text two", "the end"}),
      {gfx::RectF(72.0f, 85.0f, 8.0f, 13.0f),
       gfx::RectF(100.0f, 85.0f, 117.0f, 13.0f),
       gfx::RectF(72.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(72.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(72.0f, 190.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // The section heading must stay a heading, not become a section header.
  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kHeading, first_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldPureNumberInMarginClassifiedAsFooterNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Normal body text.
  // Run 3: Bold pure page number in the bottom margin (y = 920 >= 900).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, bold_style},
      MakeCharVector({"body1", "body2", "end", "42"}),
      {gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  // The bold pure number in the bottom margin must be classified as a footer,
  // not a heading.
  const ui::AXNode* footer_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldPureNumberInMarginClassifiedAsHeaderNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Bold pure page number in the top margin (bottom = 70 <= 100).
  // Runs 1-3: Normal body text.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {bold_style, normal_style, normal_style, normal_style},
      MakeCharVector({"42", "body1", "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // The bold pure number in the top margin must be classified as a section
  // header, not a heading.
  const ui::AXNode* header_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicLargePureNumberInMarginClassifiedAsFooterNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Normal body text, establishing a median font size of 10.
  // Run 3: Pure page number in the bottom margin (y = 920 >= 900), set larger
  // than body text. A bare digit in a margin is a page number at any size.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 14.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"body1", "body2", "end", "42"}),
      {gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  // The larger pure number in the bottom margin must be classified as a
  // footer, not a heading.
  const ui::AXNode* footer_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicTopMarginHeaderDemotedToParagraphOnNormalLineSpacing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Number at page top inside margin (y = 50, bottom = 65 <= 100).
  // Initially classified as a header in CreateBlockLevelNode.
  // Runs 1-4: Subsequent lines of the body paragraph continuing with tight,
  // regular line spacing (15pt). Because there is no line spacing break between
  // Run 0 and Run 1, the block must be demoted to a paragraph and continue
  // growing rather than being severed as an isolated header.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"42", "line2", "line3", "line4", "end"}),
      {gfx::RectF(50.0f, 50.0f, 20.0f, 15.0f),
       gfx::RectF(50.0f, 65.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 80.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 95.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 110.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // All runs should be grouped into a single body paragraph block.
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBottomMarginFooterDemotedToParagraphOnNormalLineSpacing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Pure number starting a footnote inside bottom 10% margin (y = 920 >=
  // 900). Initially classified as a footer in CreateBlockLevelNode.
  // Run 1: Footnote text on the same line at y = 920.
  // Runs 2-4: Subsequent lines of the footnote continuing with tight, regular
  // line spacing (15pt). Because there is no line spacing break between the
  // first line and Run 2, the block must be demoted to a paragraph and continue
  // growing rather than being severed as an isolated footer.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"8", "footnote line 1", "footnote line 2",
                      "footnote line 3", "end"}),
      {gfx::RectF(50.0f, 920.0f, 20.0f, 15.0f),
       gfx::RectF(75.0f, 920.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 935.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 950.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 965.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // All runs should be grouped into a single paragraph block.
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperscriptFootnoteMarkerInBottomMarginNotClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text establishing a median font size of 10. The long run
  // keeps the page text-dense so the markers do not lower the median.
  // Runs 3-4: Footnote in the 90-95% page-number margin (y = 920), with
  // superscript marker "1" (size 6) and footnote text (size 10).
  // Runs 5-6: Footnote in the bottom 5% margin (y = 955 >= 950), with
  // superscript marker "2" (size 5) and smaller-than-median footnote text
  // (size 8 < 10).
  // Both the superscript markers and the footnote text following them on the
  // same line must stay paragraphs rather than becoming footers.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 6.0f, 10.0f, 5.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "body3", "1", "first note", "2",
                      "second note"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 917.0f, 8.0f, 10.0f),
       gfx::RectF(60.0f, 920.0f, 300.0f, 15.0f),
       gfx::RectF(50.0f, 954.0f, 6.0f, 8.0f),
       gfx::RectF(58.0f, 955.0f, 300.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // All blocks must be paragraphs: the bare digits are footnote markers
  // annotating footnote text, not footers.
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
  }

  // Each footnote block starts with a superscript staticText node for the
  // marker, followed by a regular staticText node for the footnote text.
  const ui::AXNode* footnote_block = page->GetChildAtIndex(1u);
  ASSERT_EQ(2u, footnote_block->GetChildCount());
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            footnote_block->GetChildAtIndex(0u)->data().GetTextPosition());
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            footnote_block->GetChildAtIndex(1u)->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperscriptFootnoteMarkerInTopMarginNotClassifiedAsHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Superscript marker "1" at font size 6 inside the top 10% margin
  // (bottom = 57 <= 100), sharing its visual line with run 1.
  // Run 1: The larger text the marker annotates. The 6/10 = 0.6 size ratio is
  // below the 0.85 marker threshold, so the marker must not become a header.
  // Runs 2-4: Body text establishing a median font size of 10.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{6.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1", "annotated text", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 47.0f, 8.0f, 10.0f),
       gfx::RectF(60.0f, 50.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 300.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 315.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 330.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // The marker annotates body content, so it must not be classified as a
  // header even though a bare digit in the top margin is normally a page
  // number.
  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldSuperscriptFootnoteMarkerNotPromotedToHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text establishing a median font size of 10.
  // Run 3: A bold superscript marker "1" at font size 6 in the bottom margin
  // (y = 917 >= 900). `CreateBlockLevelNode()` resolves the header and footer
  // role for bare digits before classifying headings, and that check now
  // declines to classify markers. The marker must not fall through and be
  // promoted to a heading on the strength of its bold styling instead.
  // Run 4: The larger footnote text the marker annotates, on the same line.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 6.0f, 10.0f},
      {normal_style, normal_style, normal_style, bold_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "1", "footnote text"}),
      {gfx::RectF(50.0f, 150.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 165.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 180.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 917.0f, 8.0f, 10.0f),
       gfx::RectF(60.0f, 920.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  // The marker is body content: neither a footer nor a heading.
  const ui::AXNode* marker_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, marker_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, marker_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSuperscriptDetected) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Body text "Hello" at font size 10 (top = 100, height = 15).
  // Run 1: Superscript marker "1" at font size 6 (top = 97, height = 10).
  // Run 2: Trailing text "world" at font size 10 (top = 100, height = 15).
  // Runs 3-4: Additional body text to establish median font size 10. The long
  // run keeps the page text-dense so the marker does not lower the median.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Hello", "1", "world", kLongBodyText, "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(112.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());
  ASSERT_EQ(3u, first_block->GetChildCount());

  const ui::AXNode* lead_text = first_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, lead_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, lead_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      lead_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
      "Hello"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            lead_text->data().GetTextPosition());

  const ui::AXNode* sup_text = first_block->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, sup_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      sup_text->GetStringAttribute(ax::mojom::StringAttribute::kName), "1"));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());
  EXPECT_FALSE(
      sup_text->HasStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  const ui::AXNode* trail_text = first_block->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, trail_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, trail_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      trail_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
      "world"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            trail_text->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSuperscriptDetectedBeforeWordSpace) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Superscript marker "1" at font size 6 (right = 58).
  // Run 1: Text "with" at font size 10 (x = 72, height = 12). It has no
  // capitals or descenders, so the word space before it (gap = 14) is wider
  // than its height.
  // Runs 2-3: Additional body text to establish median font size 10.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1", "with", kLongBodyText, "body2"}),
      {gfx::RectF(50.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(72.0f, 100.0f, 40.0f, 12.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());
  ASSERT_EQ(2u, first_block->GetChildCount());

  const ui::AXNode* sup_text = first_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, sup_text->GetRole());
  EXPECT_TRUE(sup_text->GetStringAttribute(ax::mojom::StringAttribute::kName)
                  .starts_with("1"));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());

  const ui::AXNode* trail_text = first_block->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, trail_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, trail_text->GetRole());
  EXPECT_TRUE(trail_text->GetStringAttribute(ax::mojom::StringAttribute::kName)
                  .starts_with("with"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            trail_text->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSubscriptDetected) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Body text "H" at font size 10 (top = 100, bottom = 115).
  // Run 1: Subscript "2" at font size 6, lowered below the host's baseline
  //        (top = 108, bottom = 118).
  // Run 2: Trailing text "O" at font size 10 (top = 100, height = 15).
  // Runs 3-4: Additional body text to establish median font size 10. The long
  // run keeps the page text-dense so the subscript does not lower the median.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"H", "2", "O", kLongBodyText, "body2"}),
      {gfx::RectF(50.0f, 100.0f, 15.0f, 15.0f),
       gfx::RectF(66.0f, 108.0f, 8.0f, 10.0f),
       gfx::RectF(75.0f, 100.0f, 15.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());
  ASSERT_EQ(3u, first_block->GetChildCount());

  const ui::AXNode* lead_text = first_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, lead_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, lead_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      lead_text->GetStringAttribute(ax::mojom::StringAttribute::kName), "H"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            lead_text->data().GetTextPosition());

  const ui::AXNode* sub_text = first_block->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, sub_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, sub_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      sub_text->GetStringAttribute(ax::mojom::StringAttribute::kName), "2"));
  EXPECT_EQ(ax::mojom::TextPosition::kSubscript,
            sub_text->data().GetTextPosition());
  EXPECT_FALSE(
      sub_text->HasStringAttribute(ax::mojom::StringAttribute::kHtmlTag));

  const ui::AXNode* trail_text = first_block->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, trail_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, trail_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      trail_text->GetStringAttribute(ax::mojom::StringAttribute::kName), "O"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            trail_text->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSuperOrSubScriptDetectionDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Hello", "1", "world", "body1", "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(112.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
    EXPECT_FALSE(
        child->HasStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperOrSubScriptNotDetectedForPunctuation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 1 is the comma separating two citation markers. It is small and sits
  // low enough to be geometrically indistinguishable from a subscript, but it
  // carries no letters or digits, so it must not be marked as one.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 4.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Hello", ", ", "world", "body1", "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 108.0f, 4.0f, 6.0f),
       gfx::RectF(108.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
    EXPECT_FALSE(
        child->HasStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperOrSubScriptNotDetectedForSmallCaps) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 1 is an acronym set in small caps: smaller than the body text around
  // it, but sharing its baseline (bottom = 115) rather than dropping below it,
  // so it is not a subscript.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Hello ", "NASA", " world", "body1", "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 103.0f, 30.0f, 12.0f),
       gfx::RectF(135.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperOrSubScriptNotDetectedWhenHostHasDescender) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0 ("In this ") at size 10 shares a baseline (y = 66.67) with Run 1
  // ("example ") at size 12, whose 'p' descender lowers its glyph box bottom to
  // 69.33 (pulling its vertical center below Run 0's). Run 0's bottom sits at
  // the shared baseline rather than in the upper half of Run 1's box, so it is
  // not a superscript.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 12.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"In this ", "example ", "the font size is slightly",
                      kLongBodyText, "body2"}),
      {gfx::RectF(14.67f, 57.33f, 33.33f, 9.33f),
       gfx::RectF(53.33f, 57.33f, 65.33f, 12.0f),
       gfx::RectF(118.67f, 57.33f, 120.0f, 12.0f),
       gfx::RectF(14.67f, 140.0f, 200.0f, 12.0f),
       gfx::RectF(14.67f, 160.0f, 200.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperOrSubScriptNotDetectedForLongRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 1 is smaller and raised like a superscript relative to Run 0, but is
  // too long (more than 8 characters) to be a superscript or subscript.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"Hello ", "longer text run", " world", kLongBodyText, "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 97.0f, 80.0f, 10.0f),
       gfx::RectF(184.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperOrSubScriptNotDetectedWhenHorizontallyDistant) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0 is short, smaller text in a left column or table cell (right = 58),
  // separated by a wide horizontal gap from Run 1 on the same visual line
  // (x = 200). Neither run should be classified as a superscript or subscript.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{6.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"1", "Main column text", kLongBodyText, "body2", "body3"}),
      {gfx::RectF(50.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(200.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(200.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(200.0f, 160.0f, 200.0f, 15.0f),
       gfx::RectF(200.0f, 180.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  for (size_t i = 0; i < first_block->GetChildCount(); ++i) {
    const ui::AXNode* child = first_block->GetChildAtIndex(i);
    EXPECT_EQ(ax::mojom::TextPosition::kNone, child->data().GetTextPosition());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperscriptDetectedForFootnoteMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 1 is a dagger footnote marker. It has no letters or digits, but it is
  // a genuine superscript, so the punctuation filter must let it through. The
  // long run keeps the page text-dense so the marker does not lower the median.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Hello", "\u2020", "world", kLongBodyText, "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(112.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  ASSERT_EQ(3u, first_block->GetChildCount());

  const ui::AXNode* sup_text = first_block->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, sup_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      sup_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
      "\u2020"));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());
}

// Real geometry from a LaTeX paper's footnote: the marker is U+2217 ASTERISK
// OPERATOR set in a Computer Modern symbol font, not an ASCII asterisk.
TEST_F(PdfAccessibilityTreeTest, HeuristicSuperscriptDetectedForSymbolMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 2000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{2.67f, 8.97f, 8.97f, 8.97f, 8.97f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"\u2217 ", "Equal contribution. ", "body1", "body2", "body3"}),
      {gfx::RectF(122.0f, 993.0f, 3.0f, 4.0f),
       gfx::RectF(133.0f, 993.0f, 191.0f, 12.0f),
       gfx::RectF(99.0f, 1020.0f, 200.0f, 12.0f),
       gfx::RectF(99.0f, 1040.0f, 200.0f, 12.0f),
       gfx::RectF(99.0f, 1060.0f, 200.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  ASSERT_GT(first_block->GetChildCount(), 0u);
  const ui::AXNode* sup_text = first_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());
}

// Real geometry from a LaTeX paper's footnote: the marker is raised far enough
// that it barely overlaps the host run's box.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperscriptDetectedWhenSteeplyRaised) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1100);

  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(120.0f, 1016.0f, 229.0f, 17.0f);
  link.url = "https://github.com/facebookresearch/llama";
  link.text_range.index = 1;
  link.text_range.count = 1;
  page_objects_.links.push_back(link);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{5.98f, 8.28f, 10.9f, 10.9f, 10.9f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1", "\nhttps://github.com/facebookresearch/llama ",
                      "body1", "body2", "body3"}),
      {gfx::RectF(117.0f, 1016.0f, 3.0f, 5.33333f),
       gfx::RectF(122.0f, 1020.0f, 225.0f, 9.33325f),
       gfx::RectF(99.0f, 100.0f, 200.0f, 12.0f),
       gfx::RectF(99.0f, 120.0f, 200.0f, 12.0f),
       gfx::RectF(99.0f, 140.0f, 200.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  // The footnote block (sorted to the bottom of the page) must not be
  // classified as a footer.
  const ui::AXNode* footnote_block =
      page->GetChildAtIndex(page->GetChildCount() - 1);
  ASSERT_NE(nullptr, footnote_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, footnote_block->GetRole());
  ASSERT_GT(footnote_block->GetChildCount(), 0u);
  const ui::AXNode* sup_text = footnote_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());
}

// Real geometry from a LaTeX paper's author line: the footnote marker's glyph
// box ends exactly at the name's top edge, so the two don't overlap vertically.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSuperscriptZeroVerticalOverlapStaysInParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1100);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.5f, 4.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"AVARRETTA", "*", "ABSTRACT", "body1", "body2"}),
      {gfx::RectF(636.0f, 210.7f, 76.0f, 9.3f),
       gfx::RectF(713.3f, 206.7f, 4.0f, 4.0f),
       gfx::RectF(401.3f, 242.7f, 81.3f, 12.0f),
       gfx::RectF(401.3f, 260.0f, 200.0f, 12.0f),
       gfx::RectF(401.3f, 280.0f, 200.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GE(page->GetChildCount(), 2u);

  // "AVARRETTA" and "*" must share a single paragraph block.
  const ui::AXNode* author_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, author_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, author_block->GetRole());
  ASSERT_EQ(2u, author_block->GetChildCount());

  const ui::AXNode* author_text = author_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, author_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, author_text->GetRole());
  EXPECT_EQ("AVARRETTA",
            author_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            author_text->data().GetTextPosition());

  const ui::AXNode* sup_text = author_block->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, sup_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, sup_text->GetRole());
  EXPECT_EQ("*",
            sup_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            sup_text->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSuperscriptDetectedInsideLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // A link spanning run 0 ("Note") and run 1 (superscript "1").
  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(50.0f, 97.0f, 60.0f, 18.0f);
  link.url = kChromiumTestUrl;
  link.text_range.index = 0;
  link.text_range.count = 2;
  page_objects_.links.push_back(link);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Note", "1", "world", "body1", "body2"}),
      {gfx::RectF(50.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(102.0f, 97.0f, 8.0f, 10.0f),
       gfx::RectF(112.0f, 100.0f, 50.0f, 15.0f),
       gfx::RectF(50.0f, 140.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 160.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  ASSERT_EQ(2u, first_block->GetChildCount());

  const ui::AXNode* link_node = first_block->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, link_node);
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  ASSERT_EQ(2u, link_node->GetChildCount());

  const ui::AXNode* link_body_text = link_node->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, link_body_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      link_body_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
      "Note"));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            link_body_text->data().GetTextPosition());

  const ui::AXNode* link_sup_text = link_node->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, link_sup_text->GetRole());
  EXPECT_TRUE(base::StartsWith(
      link_sup_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
      "1"));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            link_sup_text->data().GetTextPosition());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicTextHeaderInTopMarginClassifiedAsHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Running header text at font size 8 in the top margin (bottom = 65 <=
  // 100).
  // Runs 1-3: Body text at font size 10 (establishing median font size = 10).
  // With font size 8 < median 10, the running header must be classified as a
  // section header.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Header Title", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 100.0f, 15.0f),
       gfx::RectF(50.0f, 200.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 215.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 230.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* header_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNonPageNumberFooterInBottomMargin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text at font size 10 (establishing median font size = 10).
  // Run 3: Text footer "Confidential" at font size 8 in bottom 5% margin
  // (y = 960 >= 950). Contains no digits, but satisfies the non-page-number
  // footer margin ratio (0.95), so it must be classified as a section footer.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "Confidential"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 960.0f, 100.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footer_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNonPageNumberBetween90And95PercentNotClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text at font size 10 (establishing median font size = 10).
  // Run 3: Text footer "Confidential" at font size 8 at y = 920.
  // Because it contains no digits, it is subject to the 95% non-page-number
  // margin (y >= 950). At y = 920, it is outside that band and must not be
  // classified as a section footer.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "Confidential"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 920.0f, 100.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicPageNumberBetween90And95PercentClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text at font size 10 (establishing median font size = 10).
  // Run 3: Narrow text containing digits ("Page 1") at font size 8 at y = 920.
  // Because it is a page number, it qualifies under the 90% margin (y >= 900),
  // and must be classified as a section footer.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "Page 1"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 920.0f, 50.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footer_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());
}

// A Roman numeral at body text size in the bottom margin is a page number, like
// a bare digit.
TEST_F(PdfAccessibilityTreeTest, HeuristicRomanPageNumberInFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"body1", "body2", "end", "iv"}),
      {gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUppercaseRomanPageNumberInHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: "XII" in the top margin (bottom = 70 <= 100).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"XII", "body1", "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 30.0f, 20.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kSectionHeader,
            page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(1u)->GetRole());
}

// A Roman numeral run beside a running head on the same line is a page number.
TEST_F(PdfAccessibilityTreeTest, HeuristicRomanPageNumberBesideRunningHead) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Running head "Preface" in the top margin, smaller than body text.
  // Run 1: "iv" on the same line at body text size, which only counts as a
  // header because it's a page number.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Preface", "iv", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 70.0f, 20.0f),
       gfx::RectF(700.0f, 50.0f, 20.0f, 20.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kSectionHeader,
            page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(1u)->GetRole());
}

// Narrow text starting or ending with a Roman numeral qualifies under the 90%
// page number margin, like "Page 1".
TEST_F(
    PdfAccessibilityTreeTest,
    HeuristicRomanPageNumberWithTextBetween90And95PercentClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "Page iv"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 920.0f, 60.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());
}

// Dashes around a Roman numeral page number are skipped.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicDashedRomanPageNumberBetween90And95PercentClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({kLongBodyText, "body2", "end", "- iv -"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 920.0f, 60.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicBoldRomanPageNumberInMarginClassifiedAsFooterNotHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 3: Bold Roman page number in the bottom margin, larger than body text.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 14.0f},
      {normal_style, normal_style, normal_style, bold_style},
      MakeCharVector({"body1", "body2", "end", "iv"}),
      {gfx::RectF(50.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 190.0f, 200.0f, 20.0f),
       gfx::RectF(50.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());
}

// Text that looks like a Roman numeral but isn't one, or the pronoun "I",
// doesn't qualify under the 90% page number margin.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicRomanLikeTextBetween90And95PercentNotClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Runs 3-5: Narrow lines in the 90-95% band that only a page number could
  // qualify for. None of them are Roman numerals: "MIX" is above the max,
  // "iiii" isn't standard, and the pronoun "I" doesn't count.
  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 8.0f, 8.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector(
          {kLongBodyText, "body2", "end", "MIX", "iiii", "so did I"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 905.0f, 40.0f, 10.0f),
       gfx::RectF(50.0f, 920.0f, 40.0f, 10.0f),
       gfx::RectF(50.0f, 935.0f, 80.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    EXPECT_NE(ax::mojom::Role::kSectionFooter,
              page->GetChildAtIndex(i)->GetRole());
  }
}

// Narrow Roman list items (both combined and standalone markers) in the top or
// bottom 10% margin stay list items instead of becoming headers or footers.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicRomanListItemsInMarginNotClassifiedAsHeaderFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"(i) pear", "(ii)", "plum", "i. fig",
                                 "ii. kiwi", "iii. apple", "iv.", "date"},
                                {gfx::RectF(100.0f, 50.0f, 80.0f, 15.0f),
                                 gfx::RectF(100.0f, 70.0f, 25.0f, 15.0f),
                                 gfx::RectF(130.0f, 70.0f, 50.0f, 15.0f),
                                 gfx::RectF(100.0f, 860.0f, 80.0f, 15.0f),
                                 gfx::RectF(100.0f, 880.0f, 80.0f, 15.0f),
                                 gfx::RectF(100.0f, 900.0f, 80.0f, 15.0f),
                                 gfx::RectF(100.0f, 920.0f, 20.0f, 15.0f),
                                 gfx::RectF(125.0f, 920.0f, 40.0f, 15.0f)});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"pear", "plum"},
                   {"(i) ", "(ii) "});
  CheckOrderedList(page->GetChildAtIndex(1u), {"fig", "kiwi", "apple", "date"},
                   {"i. ", "ii. ", "iii. ", "iv. "});
}

// A standalone "I" run followed by styled text on the same narrow line in a
// margin stays a paragraph rather than being treated as a Roman page number.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicPronounISplitRunInMarginNotClassifiedAsHeaderFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo italic_style = CreateNormalStyle();
  italic_style.is_italic = true;
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"I ", "send regards", "body1", "body2", "I ", "send regards"},
      {gfx::RectF(100.0f, 50.0f, 10.0f, 20.0f),
       gfx::RectF(110.0f, 50.0f, 100.0f, 20.0f),
       gfx::RectF(100.0f, 150.0f, 200.0f, 20.0f),
       gfx::RectF(100.0f, 170.0f, 200.0f, 20.0f),
       gfx::RectF(100.0f, 920.0f, 10.0f, 20.0f),
       gfx::RectF(110.0f, 920.0f, 100.0f, 20.0f)},
      /*directions=*/{},
      {normal_style, italic_style, normal_style, normal_style, normal_style,
       italic_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(1u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(2u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicMinPageHeightDisablesHeaderFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // Page height 80 is below kMinHeaderFooterPageHeight (100).
  page_info_.bounds = gfx::Rect(0, 0, 800, 80);

  // Run 0: "42" at page top (y = 5).
  // Runs 1-3: Body text at y = 25, 40, 55.
  // Because page height < 100, "42" must not be classified as a section header.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"42", "body1", "body2", "end"}),
      {gfx::RectF(50.0f, 5.0f, 20.0f, 10.0f),
       gfx::RectF(50.0f, 25.0f, 200.0f, 10.0f),
       gfx::RectF(50.0f, 40.0f, 200.0f, 10.0f),
       gfx::RectF(50.0f, 55.0f, 200.0f, 10.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    EXPECT_EQ(ax::mojom::Role::kParagraph, block->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNonAlphanumericInMarginNotHeaderFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: "---" decorative rule in top margin (bottom = 60 <= 100).
  // Runs 1-3: Body text below top margin with normal line spacing.
  // Because "---" contains no alphanumeric characters, it must not be
  // classified as a section header.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"---", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 100.0f, 10.0f),
       gfx::RectF(50.0f, 200.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 215.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 230.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNonAsciiTextInTopMarginClassifiedAsHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Greek running header in the top margin (bottom = 60 <= 100) at font
  // size 8. Its letters are alphanumeric but lie outside ASCII, so they are
  // only recognized after the text is decoded as UTF-8.
  // Runs 1-3: Body text at font size 10 (establishing median font size = 10).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Κεφάλαιο", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 100.0f, 10.0f),
       gfx::RectF(50.0f, 200.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 215.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 230.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* header_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNonAsciiSymbolsInMarginNotHeaderFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Decorative multi-byte symbols in the top margin (bottom = 60 <=
  // 100). None of them are alphanumeric, so the run must not be classified as
  // a section header. This also guards against a decoding error that treats
  // the individual bytes of a multi-byte symbol as characters.
  // Runs 1-3: Body text below the top margin with normal line spacing.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"★—★", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 50.0f, 100.0f, 10.0f),
       gfx::RectF(50.0f, 200.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 215.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 230.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicParagraphBreaksBeforeTopMarginHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Body text in top margin (y = 20, bottom = 35 <= 100) at median font
  // size 10.
  // Run 1: Running header "Section Title" at font size 8 in top margin
  // (y = 35, bottom = 50 <= 100), placed immediately below Run 0 with tight
  // line spacing (15pt).
  // Runs 2-4: Body text establishing median font size 10.
  // Even without a large line spacing break, transitioning into a header
  // must break the paragraph so the header is not absorbed into the body text.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 8.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector(
          {"body text", "Section Title", kLongBodyText, "body2", "end"}),
      {gfx::RectF(50.0f, 20.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 35.0f, 100.0f, 15.0f),
       gfx::RectF(50.0f, 150.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 165.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 180.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* header_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* second_body_block = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, second_body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicFootnoteTrailingDateLineNotClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-3: Body text at font size 10 establishing median font size = 10 and
  // normal line spacing = 15pt (with 5 total line spacings so
  // paragraph_spacing_threshold = 18pt).
  // Run 4: Wide first line of a footnote at font size 8 (y = 910, width = 500 >
  // max_page_number_width 240). Starts as a paragraph because its width exceeds
  // the page number threshold and y < 950.
  // Run 5: Short trailing line of the footnote at font size 8 (y = 925, width =
  // 150 <= 240) containing a date ("consultazione 16/03/2020)."). Although this
  // run qualifies as kNarrowWithNumber inside the 90% bottom margin, it follows
  // Run 4 at normal 15pt line spacing and must remain part of the footnote
  // paragraph rather than breaking into a section footer.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 8.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({kLongBodyText, "body2", "body3", "end",
                      "Wide first line of footnote text with URL",
                      "consultazione 16/03/2020)."}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 145.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 910.0f, 500.0f, 15.0f),
       gfx::RectF(50.0f, 925.0f, 150.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footnote_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footnote_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, footnote_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicPureNumberBreaksIntoFooterOnNormalLineSpacing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-5: Body text at font size 10 running down to the bottom of the page
  // with 15pt line spacing, giving a paragraph_spacing_threshold of 18pt.
  // Run 6: A bare page number at y = 930, only 15pt below the last body line,
  // so there is no paragraph-sized gap. A digits-only run in the bottom margin
  // is still a page number, so it must break away into a section footer rather
  // than being absorbed into the body paragraph.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector(
          {"body1", "body2", "body3", "body4", "body5", "body6", "42"}),
      {gfx::RectF(50.0f, 840.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 855.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 870.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 885.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 900.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 915.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 930.0f, 20.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footer_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSingleLineFullWidthFootnoteNotClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-3: Body text at font size 10 establishing a median font size of 10.
  // Run 4: The marker of a single-line footnote at y = 920, inside the 90%
  // page number margin. It is a bare digit set at the same size as the footnote
  // text, so it is not a superscript marker and reads as a page number, which
  // starts a section footer block.
  // Run 5: The footnote text sharing the marker's line at 500px wide, over the
  // 240px page number width. Wide text beside a page number reads as body
  // content, so the block must be demoted back to a paragraph.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 8.0f, 8.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({kLongBodyText, "body2", "body3", "end", "1",
                      "See Smith (2020) for a discussion of these standards."}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 115.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 130.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 145.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 920.0f, 8.0f, 12.0f),
       gfx::RectF(60.0f, 920.0f, 500.0f, 12.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footnote_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, footnote_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, footnote_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicLeftAndRightSideMarginsClassifiedAsFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // With width 800, left_margin = 68 (8.5%) and right_margin = 732 (91.5%).
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-1: Consecutive line numbers ("1", "2") in the left side margin
  // (right = 35 <= 68) at normal 15pt line spacing. They should stay grouped in
  // a single kSectionFooter block without being demoted to kParagraph.
  // Runs 2-4: Body text at x = 100..400 (establishing median font size = 10 and
  // normal line spacing = 15pt).
  // Run 5: Side-margin artifact ("DRAFT") in the right side margin
  // (x = 740 >= 732) at normal 15pt vertical spacing below Run 4. It should
  // break away from the body paragraph into its own kSectionFooter block.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"1", "2", "body1", "body2", "body3", "DRAFT"}),
      {gfx::RectF(20.0f, 200.0f, 15.0f, 15.0f),
       gfx::RectF(20.0f, 215.0f, 15.0f, 15.0f),
       gfx::RectF(100.0f, 200.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 215.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 230.0f, 300.0f, 15.0f),
       gfx::RectF(740.0f, 245.0f, 40.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  const ui::AXNode* left_margin_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, left_margin_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, left_margin_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* right_margin_block = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, right_margin_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, right_margin_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicLeftSideMarginRunWithSameLineBodyTextDemotedToParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // With width 800, left_margin = 68 (8.5%) and max_page_number_width = 240.
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text at x = 100..400.
  // Run 3: A bullet/marker "[1]" in the left side margin (x = 40, right = 55 <=
  // 68) at y = 300. Starts a block with role kSectionFooter.
  // Run 4: Short body text ("Short item") on the same visual line (y = 300) at
  // x = 80 (outside the left side margin), with width = 100 (still <=
  // max_page_number_width 240). Because Run 4 is outside the side margin on the
  // same line, the block must be demoted from kSectionFooter to kParagraph.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"body1", "body2", "body3", "[1]", "Short item"}),
      {gfx::RectF(100.0f, 150.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 165.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 180.0f, 300.0f, 15.0f),
       gfx::RectF(40.0f, 300.0f, 15.0f, 15.0f),
       gfx::RectF(80.0f, 300.0f, 100.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* list_item_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, list_item_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, list_item_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicTopCornerHeaderInSideMarginClassifiedAsHeader) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Page number "1" in the top-left corner (x = 20, y = 50, right = 35
  // <= 68, bottom = 65 <= 100). Runs 1-3: Body text at x = 100..400
  // establishing left_margin = 68.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"1", "body1", "body2", "end"}),
      {gfx::RectF(20.0f, 50.0f, 15.0f, 15.0f),
       gfx::RectF(100.0f, 150.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 165.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 180.0f, 300.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  // Top corner page number should be classified as a section header, not a
  // section footer.
  const ui::AXNode* header_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, header_block);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader, header_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  // Bottom edge at y = 65 on 1000px height is 7%.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeaderNormalizedLocation", 7, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.FooterNormalizedLocation", 0);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicListMarkerInLeftSideMarginPreservesList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-2: Body text at x = 100..400 establishing left_margin = 68.
  // Run 3: Standalone bullet marker in the left side margin (right = 50 <= 68).
  // Run 4: Item text on the same line at x = 80.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"body1", "body2", "end", "\xE2\x80\xA2", "List item"}),
      {gfx::RectF(100.0f, 100.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 115.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 130.0f, 300.0f, 15.0f),
       gfx::RectF(40.0f, 300.0f, 10.0f, 15.0f),
       gfx::RectF(80.0f, 300.0f, 150.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(1u), {"List item"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest,
       SideMarginFooterExcludedFromFooterNormalizedLocationMetrics) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0: Side-margin artifact in left margin (x = 20, right = 35 <= 68) at y
  // = 200. Runs 1-3: Body text at x = 100..400. Run 4: Footer in bottom margin
  // (y = 920 >= 900).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"SIDE", "body1", "body2", "end", "2"}),
      {gfx::RectF(20.0f, 200.0f, 15.0f, 15.0f),
       gfx::RectF(100.0f, 300.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 315.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 330.0f, 300.0f, 15.0f),
       gfx::RectF(100.0f, 920.0f, 20.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // Side-margin artifact is classified as kSectionFooter, but excluded from
  // FooterNormalizedLocation metrics because it does not sit in the bottom
  // margin.
  const ui::AXNode* side_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, side_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, side_block->GetRole());

  const ui::AXNode* body_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());

  const ui::AXNode* footer_block = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, footer_block);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer_block->GetRole());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.FooterNormalizedLocation", 92, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNarrowMarginPageClampsSideMarginsToBodyRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  // Default 8.5% left_margin is 68.0f on an 800px-wide page.
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Runs 0-1: Wide body lines at x = 100.
  // Run 2: A narrow column run starting at x = 30 with width = 45 (right = 75 >
  // initial_left_margin 68), which straddles the initial left margin and clamps
  // left_margin down from 68 to 30 even though its width (45) is less than 68.
  // Run 3: A short wrapped line ("AI") in that same column starting at x = 30
  // with width = 25 (right = 55). With left_margin clamped to 30, right = 55 >
  // 30 is outside the side margin and remains a paragraph.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Body line 1", "Body line 2", "Column", "AI"}),
      {gfx::RectF(100.0f, 150.0f, 500.0f, 15.0f),
       gfx::RectF(100.0f, 165.0f, 500.0f, 15.0f),
       gfx::RectF(30.0f, 180.0f, 45.0f, 15.0f),
       gfx::RectF(30.0f, 195.0f, 25.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* body_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, body_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, body_block->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGraphicsFigure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Run 0 is inside a tall template form (>= 85% of page height) and run 3 is
  // inside a large background form (>= 80% of page area); both should be
  // ignored as templates rather than grouped into kFigure nodes.
  // Runs 1 and 2 are inside an embedded graphic and have a tiny font size (6pt)
  // with many characters, while body text runs (0, 3, 4) are 10pt. Because
  // graphic text runs are excluded from page property calculations, the median
  // font size remains 10pt and the body text is not misclassified as headings.
  chrome_pdf::AccessibilityFormGraphicInfo tall_template;
  tall_template.bounds = gfx::RectF(0.0f, 0.0f, 100.0f, 850.0f);
  tall_template.text_range.index = 0;
  tall_template.text_range.count = 1;
  page_objects_.graphics.push_back(tall_template);

  chrome_pdf::AccessibilityFormGraphicInfo graphic;
  graphic.bounds = gfx::RectF(40.0f, 190.0f, 300.0f, 120.0f);
  graphic.text_range.index = 1;
  graphic.text_range.count = 2;
  page_objects_.graphics.push_back(graphic);

  chrome_pdf::AccessibilityFormGraphicInfo large_area_template;
  large_area_template.bounds = gfx::RectF(0.0f, 0.0f, 800.0f, 800.0f);
  large_area_template.text_range.index = 3;
  large_area_template.text_range.count = 1;
  page_objects_.graphics.push_back(large_area_template);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 6.0f, 6.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Body before", kLongBodyText, kLongBodyText,
                      "Body after 1", "Body after 2"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(60.0f, 200.0f, 100.0f, 10.0f),
       gfx::RectF(60.0f, 250.0f, 100.0f, 10.0f),
       gfx::RectF(50.0f, 400.0f, 200.0f, 15.0f),
       gfx::RectF(50.0f, 415.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  const ui::AXNode* para_before = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, para_before);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para_before->GetRole());

  const ui::AXNode* figure_node = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, figure_node);
  EXPECT_EQ(ax::mojom::Role::kFigure, figure_node->GetRole());
  EXPECT_TRUE(figure_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, figure_node->GetChildCount());

  const ui::AXNode* static_text = figure_node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(2u, static_text->GetChildCount());

  const ui::AXNode* para_after = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, para_after);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para_after->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGraphicsIgnoredWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  chrome_pdf::AccessibilityFormGraphicInfo graphic;
  graphic.bounds = gfx::RectF(40.0f, 190.0f, 300.0f, 120.0f);
  graphic.text_range.index = 1;
  graphic.text_range.count = 1;
  page_objects_.graphics.push_back(graphic);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"Body before", "Graphic text", "Body after"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f),
       gfx::RectF(60.0f, 200.0f, 100.0f, 15.0f),
       gfx::RectF(50.0f, 300.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(i)->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicFiltersSub5pxUnlabeledImages) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Images anchored at text run 0: a 100x1 horizontal scanline slice and a
  // 1x100 vertical spacer should be filtered out, while a 5x5 unlabeled image
  // at the minimum dimension threshold should be kept.
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 10.0f, 100.0f, 1.0f), /*page_object_index=*/0);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 12.0f, 1.0f, 100.0f), /*page_object_index=*/1);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 20.0f, 5.0f, 5.0f), /*page_object_index=*/2);

  // Remaining images after text runs (text_run_index = 1): a 4x4 unlabeled
  // image should be filtered out, while a 1x1 image with explicit alt text and
  // a 50x50 unlabeled image should be kept.
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/1,
      gfx::RectF(10.0f, 150.0f, 4.0f, 4.0f), /*page_object_index=*/3);
  page_objects_.images.emplace_back(
      /*alt_text=*/"Tiny icon", /*text_run_index=*/1,
      gfx::RectF(10.0f, 160.0f, 1.0f, 1.0f), /*page_object_index=*/4);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/1,
      gfx::RectF(10.0f, 170.0f, 50.0f, 50.0f), /*page_object_index=*/5);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f}, {normal_style}, MakeCharVector({"Body text"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // The pre-anchored 5x5 image stays in the text paragraph; the two kept
  // unanchored images are placed in their own paragraphs below it.
  const ui::AXNode* para = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, para);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  ASSERT_EQ(2u, para->GetChildCount());

  const ui::AXNode* anchored_image = para->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, anchored_image);
  EXPECT_EQ(ax::mojom::Role::kImage, anchored_image->GetRole());
  CompareRect(gfx::RectF(10.0f, 20.0f, 5.0f, 5.0f),
              anchored_image->data().relative_bounds.bounds);

  const ui::AXNode* static_text = para->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ("Body text",
            static_text->GetStringAttribute(ax::mojom::StringAttribute::kName));

  CheckImageParagraph(page->GetChildAtIndex(1u), "Tiny icon");
  CompareRect(gfx::RectF(10.0f, 160.0f, 1.0f, 1.0f),
              page->GetChildAtIndex(1u)->data().relative_bounds.bounds);
  CheckImageParagraph(
      page->GetChildAtIndex(2u),
      l10n_util::GetStringUTF8(IDS_AX_UNLABELED_IMAGE_ROLE_DESCRIPTION));
  CompareRect(gfx::RectF(10.0f, 170.0f, 50.0f, 50.0f),
              page->GetChildAtIndex(2u)->data().relative_bounds.bounds);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSub5pxImagesPreservedWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 10.0f, 100.0f, 1.0f), /*page_object_index=*/0);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/1,
      gfx::RectF(10.0f, 170.0f, 4.0f, 4.0f), /*page_object_index=*/1);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f}, {normal_style}, MakeCharVector({"Body text"}),
      {gfx::RectF(50.0f, 100.0f, 200.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* para = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, para);
  ASSERT_EQ(3u, para->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kImage, para->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kStaticText, para->GetChildAtIndex(1u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kImage, para->GetChildAtIndex(2u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicPageWithOnlySub5pxImages) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 10.0f, 100.0f, 1.0f), /*page_object_index=*/0);
  page_objects_.images.emplace_back(
      /*alt_text=*/"", /*text_run_index=*/0,
      gfx::RectF(10.0f, 12.0f, 1.0f, 100.0f), /*page_object_index=*/1);

  CreatePdfAccessibilityTree();
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  EXPECT_EQ(0u, page->GetChildCount());
}

class PdfAccessibilityTreeHeuristicImageOrderTest
    : public PdfAccessibilityTreeTest {
 protected:
  void SetUp() override {
    PdfAccessibilityTreeTest::SetUp();
    feature_list_.InitWithFeatures(
        {::features::kPdfAccessibilityHeuristicEnhancements},
        {chrome_pdf::features::kPdfTags});
    page_info_.bounds = gfx::Rect(0, 0, 800, 1000);
  }

  const ui::AXNode* BuildPage(
      const std::vector<std::string>& words,
      const std::vector<gfx::RectF>& text_bounds,
      const std::vector<std::pair<std::string_view, gfx::RectF>>& images,
      const std::vector<chrome_pdf::AccessibilityTextDirection>& directions =
          {}) {
    CHECK(page_objects_.images.empty());
    for (size_t i = 0; i < images.size(); ++i) {
      page_objects_.images.emplace_back(std::string(images[i].first),
                                        words.size(), images[i].second, i);
    }
    return SetUpUniformHeuristicPage(words, text_bounds, directions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest, SortsImagesByYThenX) {
  ASSERT_NE(nullptr, BuildPage({}, {},
                               {{"Bottom", {10.0f, 200.0f, 50.0f, 50.0f}},
                                {"TopRight", {100.0f, 50.0f, 50.0f, 50.0f}},
                                {"TopLeft", {10.0f, 50.0f, 50.0f, 50.0f}}}));
  const ui::AXNode* root = pdf_accessibility_tree_->GetRoot();
  constexpr std::array<std::string_view, 3> kExpected = {"TopLeft", "TopRight",
                                                         "Bottom"};
  for (size_t i = 0; i < kExpected.size(); ++i) {
    const ui::AXNode* image = GetImageNode(root, 0u, i);
    ASSERT_NE(nullptr, image);
    EXPECT_EQ(kExpected[i],
              image->GetStringAttribute(ax::mojom::StringAttribute::kName));
  }
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       PlacesImagesBeforeBetweenAndAfterText) {
  const ui::AXNode* page = BuildPage(
      {"First", "Second"},
      {{50.0f, 200.0f, 100.0f, 12.0f}, {50.0f, 500.0f, 100.0f, 12.0f}},
      {{"After", {50.0f, 600.0f, 50.0f, 40.0f}},
       {"Mid2", {50.0f, 360.0f, 50.0f, 40.0f}},
       {"Top", {50.0f, 100.0f, 50.0f, 40.0f}},
       {"Mid1", {50.0f, 300.0f, 50.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(6u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "Top");
  CheckParagraph(page->GetChildAtIndex(1u), "First");
  CheckImageParagraph(page->GetChildAtIndex(2u), "Mid1");
  CheckImageParagraph(page->GetChildAtIndex(3u), "Mid2");
  CheckParagraph(page->GetChildAtIndex(4u), "Second");
  CheckImageParagraph(page->GetChildAtIndex(5u), "After");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       KeepsImageInMatchingColumn) {
  // Place `Right1` above `Left` so they stay in separate blocks.
  const ui::AXNode* page =
      BuildPage({"Left", "Right1", "Right2"},
                {{50.0f, 180.0f, 200.0f, 12.0f},
                 {350.0f, 150.0f, 200.0f, 12.0f},
                 {350.0f, 450.0f, 200.0f, 12.0f}},
                {{"RightImg", {350.0f, 300.0f, 200.0f, 40.0f}},
                 {"LeftImg", {50.0f, 300.0f, 200.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Left");
  CheckImageParagraph(page->GetChildAtIndex(1u), "LeftImg");
  CheckParagraph(page->GetChildAtIndex(2u), "Right1");
  CheckImageParagraph(page->GetChildAtIndex(3u), "RightImg");
  CheckParagraph(page->GetChildAtIndex(4u), "Right2");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       SkipsFooterForBodyImageOnly) {
  // Non-zero origin verifies margin detection uses page-relative coordinates.
  // Place `Right` above `Left` so they stay in separate blocks.
  page_info_.bounds = gfx::Rect(0, 1000, 800, 1000);
  const ui::AXNode* page =
      BuildPage({"Left", "Right", "Page 1"},
                {{50.0f, 180.0f, 200.0f, 12.0f},
                 {350.0f, 150.0f, 200.0f, 12.0f},
                 {50.0f, 960.0f, 60.0f, 12.0f}},
                {{"FooterLogo", {50.0f, 1980.0f, 60.0f, 15.0f}},
                 {"LeftImg", {50.0f, 1300.0f, 200.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Left");
  CheckImageParagraph(page->GetChildAtIndex(1u), "LeftImg");
  CheckParagraph(page->GetChildAtIndex(2u), "Right");
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(3u)->GetRole());
  CheckImageParagraph(page->GetChildAtIndex(4u), "FooterLogo");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       FullWidthImageSplitsTwoColumnBand) {
  const ui::AXNode* page =
      BuildPage({"LeftTop", "LeftBottom", "RightTop", "RightBottom"},
                {{50.0f, 150.0f, 200.0f, 12.0f},
                 {50.0f, 450.0f, 200.0f, 12.0f},
                 {350.0f, 150.0f, 200.0f, 12.0f},
                 {350.0f, 450.0f, 200.0f, 12.0f}},
                {{"Wide", {50.0f, 260.0f, 500.0f, 100.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "LeftTop");
  CheckParagraph(page->GetChildAtIndex(1u), "RightTop");
  CheckImageParagraph(page->GetChildAtIndex(2u), "Wide");
  CheckParagraph(page->GetChildAtIndex(3u), "LeftBottom");
  CheckParagraph(page->GetChildAtIndex(4u), "RightBottom");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       PlacesWideImageBeforeOffsetColumns) {
  const ui::AXNode* page =
      BuildPage({"Left", "Right1", "Right2"},
                {{50.0f, 450.0f, 200.0f, 12.0f},
                 {350.0f, 300.0f, 200.0f, 12.0f},
                 {350.0f, 400.0f, 200.0f, 100.0f}},
                {{"Wide", {50.0f, 150.0f, 500.0f, 50.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "Wide");
  CheckParagraph(page->GetChildAtIndex(1u), "Left");
  CheckParagraph(page->GetChildAtIndex(2u), "Right1");
  CheckParagraph(page->GetChildAtIndex(3u), "Right2");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       FallsBackWhenNoHorizontalOverlap) {
  const ui::AXNode* page = BuildPage(
      {"Top", "Bottom"},
      {{50.0f, 150.0f, 200.0f, 12.0f}, {50.0f, 400.0f, 200.0f, 12.0f}},
      {{"Side", {300.0f, 150.0f, 20.0f, 20.0f}},
       {"LeftSide", {10.0f, 150.0f, 20.0f, 20.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "LeftSide");
  CheckParagraph(page->GetChildAtIndex(1u), "Top");
  CheckImageParagraph(page->GetChildAtIndex(2u), "Side");
  CheckParagraph(page->GetChildAtIndex(3u), "Bottom");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       FallsBackWhenOnlyOverlappingBlockIsEmpty) {
  const ui::AXNode* page =
      BuildPage({"Top", "Bottom", "Empty"},
                {{50.0f, 150.0f, 200.0f, 12.0f},
                 {50.0f, 400.0f, 200.0f, 12.0f},
                 {300.0f, 550.0f, 20.0f, 0.0f}},
                {{"Side", {300.0f, 150.0f, 20.0f, 20.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Top");
  CheckImageParagraph(page->GetChildAtIndex(1u), "Side");
  CheckParagraph(page->GetChildAtIndex(2u), "Bottom");
  CheckParagraph(page->GetChildAtIndex(3u), "Empty");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       PlacesImageAfterAboveWhenBelowPrecedesInStream) {
  const ui::AXNode* page = BuildPage(
      {"Footer", "Body"},
      {{50.0f, 960.0f, 200.0f, 12.0f}, {50.0f, 150.0f, 200.0f, 12.0f}},
      {{"Side", {300.0f, 150.0f, 20.0f, 20.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Body");
  CheckImageParagraph(page->GetChildAtIndex(1u), "Side");
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(2u)->GetRole());
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       IgnoresHigherBlockEmittedLaterInColumn) {
  const ui::AXNode* page =
      BuildPage({"Left1", "Left2", "Right", "Title"},
                {{50.0f, 200.0f, 200.0f, 12.0f},
                 {50.0f, 400.0f, 200.0f, 12.0f},
                 {350.0f, 200.0f, 200.0f, 12.0f},
                 {50.0f, 120.0f, 500.0f, 12.0f}},
                {{"LeftImg", {50.0f, 300.0f, 200.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Title");
  CheckParagraph(page->GetChildAtIndex(1u), "Left1");
  CheckImageParagraph(page->GetChildAtIndex(2u), "LeftImg");
  CheckParagraph(page->GetChildAtIndex(3u), "Left2");
  CheckParagraph(page->GetChildAtIndex(4u), "Right");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       UpdatesBelowToHigherBlockInSameColumn) {
  const ui::AXNode* page = BuildPage({"LeftBottom", "Right", "LeftTop"},
                                     {{50.0f, 600.0f, 200.0f, 12.0f},
                                      {350.0f, 400.0f, 200.0f, 12.0f},
                                      {50.0f, 400.0f, 200.0f, 12.0f}},
                                     {{"Img", {50.0f, 200.0f, 200.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Right");
  CheckImageParagraph(page->GetChildAtIndex(1u), "Img");
  CheckParagraph(page->GetChildAtIndex(2u), "LeftTop");
  CheckParagraph(page->GetChildAtIndex(3u), "LeftBottom");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       KeepsOppositeSideMarginLogosOutOfColumns) {
  // Place `Right` above `Left` so they stay in separate blocks.
  const ui::AXNode* page =
      BuildPage({"Left", "Right", "Page 1"},
                {{50.0f, 180.0f, 200.0f, 12.0f},
                 {350.0f, 150.0f, 200.0f, 12.0f},
                 {490.0f, 960.0f, 60.0f, 12.0f}},
                {{"FooterLogo", {50.0f, 960.0f, 60.0f, 15.0f}},
                 {"HeaderLogo", {350.0f, 20.0f, 60.0f, 15.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "HeaderLogo");
  CheckParagraph(page->GetChildAtIndex(1u), "Left");
  CheckParagraph(page->GetChildAtIndex(2u), "Right");
  CheckImageParagraph(page->GetChildAtIndex(3u), "FooterLogo");
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(4u)->GetRole());
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       FooterLogoIgnoresSideMarginFooter) {
  // Keep `SideNote` inside the default left side margin (<= 8.5% of 800 = 68)
  // so it is classified as `kSectionFooter` above the bottom margin.
  const ui::AXNode* page =
      BuildPage({"Left", "SideNote", "Right"},
                {{100.0f, 180.0f, 200.0f, 12.0f},
                 {10.0f, 300.0f, 40.0f, 12.0f},
                 {350.0f, 150.0f, 200.0f, 12.0f}},
                {{"FooterLogo", {10.0f, 960.0f, 40.0f, 15.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Left");
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());
  CheckParagraph(page->GetChildAtIndex(2u), "Right");
  CheckImageParagraph(page->GetChildAtIndex(3u), "FooterLogo");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       DefersFullPageImageToPreserveBandSorting) {
  const ui::AXNode* page = BuildPage(
      {"Body", "Title"},
      {{50.0f, 400.0f, 200.0f, 12.0f}, {50.0f, 150.0f, 200.0f, 12.0f}},
      {{"Background", {0.0f, 0.0f, 800.0f, 1000.0f}},
       {"Figure", {50.0f, 250.0f, 50.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());
  CheckParagraph(page->GetChildAtIndex(0u), "Title");
  CheckImageParagraph(page->GetChildAtIndex(1u), "Figure");
  const ui::AXNode* body = page->GetChildAtIndex(2u);
  ASSERT_EQ(2u, body->GetChildCount());
  EXPECT_EQ("Body", body->GetChildAtIndex(0u)->GetStringAttribute(
                        ax::mojom::StringAttribute::kName));
  EXPECT_EQ("Background", body->GetChildAtIndex(1u)->GetStringAttribute(
                              ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       PlacesImagesAroundListAndTable) {
  constexpr std::array<float, 3> kTableRowBoundaries = {300.0f, 330.0f, 360.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kGridTableColumnBoundaries, kTableRowBoundaries);
  const ui::AXNode* page =
      BuildPage({"• ", "Item1", "• ", "Item2", "A1", "B1", "A2", "B2"},
                {{50.0f, 150.0f, 8.0f, 12.0f},
                 {65.0f, 150.0f, 80.0f, 12.0f},
                 {50.0f, 170.0f, 8.0f, 12.0f},
                 {65.0f, 170.0f, 80.0f, 12.0f},
                 {55.0f, 305.0f, 40.0f, 12.0f},
                 {105.0f, 305.0f, 40.0f, 12.0f},
                 {55.0f, 335.0f, 40.0f, 12.0f},
                 {105.0f, 335.0f, 40.0f, 12.0f}},
                {{"AfterTable", {50.0f, 420.0f, 60.0f, 30.0f}},
                 {"Between", {50.0f, 230.0f, 60.0f, 30.0f}},
                 {"BeforeList", {50.0f, 110.0f, 60.0f, 30.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "BeforeList");
  EXPECT_EQ(ax::mojom::Role::kList, page->GetChildAtIndex(1u)->GetRole());
  CheckImageParagraph(page->GetChildAtIndex(2u), "Between");
  EXPECT_EQ(ax::mojom::Role::kTable, page->GetChildAtIndex(3u)->GetRole());
  CheckImageParagraph(page->GetChildAtIndex(4u), "AfterTable");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       SortsImagesRightToLeftOnRtlPage) {
  const ui::AXNode* page =
      BuildPage({"Body"}, {{200.0f, 400.0f, 200.0f, 12.0f}},
                {{"Bottom", {10.0f, 200.0f, 50.0f, 50.0f}},
                 {"TopLeft", {10.0f, 50.0f, 50.0f, 50.0f}},
                 {"TopRight", {100.0f, 50.0f, 50.0f, 50.0f}}},
                {chrome_pdf::AccessibilityTextDirection::kRightToLeft});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "TopRight");
  CheckImageParagraph(page->GetChildAtIndex(1u), "TopLeft");
  CheckImageParagraph(page->GetChildAtIndex(2u), "Bottom");
  CheckParagraph(page->GetChildAtIndex(3u), "Body");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       PlacesSameRowImagesRightToLeftOnRtlPage) {
  // The two `kNone` runs check that neutral runs don't count toward the page
  // direction.
  const ui::AXNode* page =
      BuildPage({"Hi", "1", "2"},
                {{200.0f, 150.0f, 200.0f, 12.0f},
                 {200.0f, 400.0f, 20.0f, 12.0f},
                 {200.0f, 500.0f, 20.0f, 12.0f}},
                {{"LeftSide", {100.0f, 150.0f, 20.0f, 20.0f}},
                 {"RightSide", {450.0f, 150.0f, 20.0f, 20.0f}}},
                {chrome_pdf::AccessibilityTextDirection::kRightToLeft,
                 chrome_pdf::AccessibilityTextDirection::kNone,
                 chrome_pdf::AccessibilityTextDirection::kNone});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "RightSide");
  CheckParagraph(page->GetChildAtIndex(1u), "Hi");
  CheckImageParagraph(page->GetChildAtIndex(2u), "LeftSide");
  CheckParagraph(page->GetChildAtIndex(3u), "1");
  CheckParagraph(page->GetChildAtIndex(4u), "2");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       KeepsLeftToRightOrderWhenLtrTextOutnumbersRtl) {
  const ui::AXNode* page =
      BuildPage({"Top", "Bottom", "Quote"},
                {{100.0f, 150.0f, 200.0f, 12.0f},
                 {100.0f, 400.0f, 200.0f, 12.0f},
                 {100.0f, 600.0f, 200.0f, 12.0f}},
                {{"RightSide", {350.0f, 150.0f, 20.0f, 20.0f}},
                 {"LeftSide", {10.0f, 150.0f, 20.0f, 20.0f}}},
                {chrome_pdf::AccessibilityTextDirection::kLeftToRight,
                 chrome_pdf::AccessibilityTextDirection::kLeftToRight,
                 chrome_pdf::AccessibilityTextDirection::kRightToLeft});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());
  CheckImageParagraph(page->GetChildAtIndex(0u), "LeftSide");
  CheckParagraph(page->GetChildAtIndex(1u), "Top");
  CheckImageParagraph(page->GetChildAtIndex(2u), "RightSide");
  CheckParagraph(page->GetChildAtIndex(3u), "Bottom");
  CheckParagraph(page->GetChildAtIndex(4u), "Quote");
}

TEST_F(PdfAccessibilityTreeHeuristicImageOrderTest,
       DoesNotReorderWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  const ui::AXNode* page = BuildPage({"Body"}, {{50.0f, 200.0f, 100.0f, 12.0f}},
                                     {{"Top", {50.0f, 50.0f, 50.0f, 40.0f}}});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  ASSERT_EQ(2u, page->GetChildAtIndex(0u)->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            page->GetChildAtIndex(0u)->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kImage,
            page->GetChildAtIndex(0u)->GetChildAtIndex(1u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicLineHelperRejectsBackwardXJump) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Run 0 is in the right column, and Run 1 jumps backward horizontally to the
  // left column on the same vertical line.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"RightColumnText", "LeftColumnText"}),
      {gfx::RectF(300.0f, 200.0f, 100.0f, 15.0f),
       gfx::RectF(50.0f, 200.0f, 100.0f, 15.0f)},
      /*char_counts=*/{},
      {chrome_pdf::AccessibilityTextDirection::kLeftToRight,
       chrome_pdf::AccessibilityTextDirection::kLeftToRight});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // The backward-X jump prevents merging onto the same line, and disjoint
  // column boundaries split them into separate paragraph blocks.
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_block->GetRole());
  ASSERT_EQ(1u, first_block->GetChildCount());
  EXPECT_EQ("RightColumnText",
            first_block->GetChildAtIndex(0u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ(ax::mojom::Role::kParagraph, second_block->GetRole());
  ASSERT_EQ(1u, second_block->GetChildCount());
  EXPECT_EQ("LeftColumnText",
            second_block->GetChildAtIndex(0u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicLineHelperRejectsBackwardXJumpDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"RightColumnText", "LeftColumnText"}),
      {gfx::RectF(300.0f, 200.0f, 100.0f, 15.0f),
       gfx::RectF(50.0f, 200.0f, 100.0f, 15.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // Without heuristic enhancements, both runs are merged into a single block.
  ASSERT_EQ(1u, page->GetChildCount());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBreakParagraphOnUpwardYJump) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Run 0 is at y = 208..215. Run 1 jumps upward to y = 200..207.
  // The distance |200 - 208| = 8 is below the default paragraph spacing
  // threshold (12), but next_run.bounds.bottom() <= current_run.bounds.y().
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"LowerLine", "UpperLine"}),
      {gfx::RectF(50.0f, 208.0f, 100.0f, 7.0f),
       gfx::RectF(50.0f, 200.0f, 100.0f, 7.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // The upward jump breaks the paragraph into two blocks, which are then
  // sorted top-to-bottom by vertical band.
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* first_block = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_block);
  EXPECT_EQ("UpperLine", first_block->GetChildAtIndex(0u)->GetStringAttribute(
                             ax::mojom::StringAttribute::kName));

  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  EXPECT_EQ("LowerLine", second_block->GetChildAtIndex(0u)->GetStringAttribute(
                             ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBreakParagraphOnUpwardYJumpDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f}, {normal_style, normal_style},
      MakeCharVector({"LowerLine", "UpperLine"}),
      {gfx::RectF(50.0f, 208.0f, 100.0f, 7.0f),
       gfx::RectF(50.0f, 200.0f, 100.0f, 7.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  // Without heuristic enhancements, both runs are merged into a single block.
  ASSERT_EQ(1u, page->GetChildCount());
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNonLeftToRightRunsKeepLineAndParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();

  // Non-LTR runs (e.g. right-to-left or bottom-to-top) are not split by the
  // left-to-right backward-X or upward-Y checks.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"RtlFirst", "RtlSecond", "VerticalUp"}),
      {gfx::RectF(200.0f, 208.0f, 80.0f, 7.0f),
       gfx::RectF(100.0f, 208.0f, 80.0f, 7.0f),
       gfx::RectF(100.0f, 200.0f, 80.0f, 7.0f)},
      /*char_counts=*/{},
      {chrome_pdf::AccessibilityTextDirection::kRightToLeft,
       chrome_pdf::AccessibilityTextDirection::kRightToLeft,
       chrome_pdf::AccessibilityTextDirection::kBottomToTop});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedList) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Shopping list:", "• ", "Apples", "●", "Bananas", "\uF0B7", "Cherries",
       "\uF0A7", "Dates", "○", "Elderberries"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),  // "Shopping list:"
          gfx::RectF(50.0f, 44.0f, 4.0f, 4.0f),     // "• "
          gfx::RectF(60.0f, 40.0f, 50.0f, 12.0f),   // "Apples"
          gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),     // "●"
          gfx::RectF(60.0f, 53.0f, 50.0f, 12.0f),   // "Bananas"
          gfx::RectF(50.0f, 70.0f, 4.0f, 4.0f),     // U+F0B7
          gfx::RectF(60.0f, 66.0f, 50.0f, 12.0f),   // "Cherries"
          gfx::RectF(50.0f, 83.0f, 4.0f, 4.0f),     // U+F0A7
          gfx::RectF(60.0f, 79.0f, 50.0f, 12.0f),   // "Dates"
          gfx::RectF(50.0f, 96.0f, 4.0f, 4.0f),     // "○"
          gfx::RectF(60.0f, 92.0f, 50.0f, 12.0f),   // "Elderberries"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Shopping list:");
  CheckUnorderedList(page->GetChildAtIndex(1u),
                     {"Apples", "Bananas", "Cherries", "Dates", "Elderberries"},
                     {"• ", "● ", "• ", "▪ ", "○ "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kUnorderedMarker, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListMaxNestingDepth", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TopLevelUnorderedListItemCount", 5, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kPageEnd, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 171, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListTerminatedByLargeGap) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "First item line 1", "First item line 2", "•", "Second item",
       "Following paragraph"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),      // Item 1 marker
          gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),   // Item 1 line 1
          gfx::RectF(45.0f, 53.0f, 100.0f, 12.0f),   // Item 1 line 2
          gfx::RectF(30.0f, 70.0f, 4.0f, 4.0f),      // Item 2 marker
          gfx::RectF(45.0f, 66.0f, 100.0f, 12.0f),   // Item 2 text
          gfx::RectF(45.0f, 101.0f, 120.0f, 12.0f),  // Following paragraph
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"First item line 1First item line 2", "Second item"},
                     "• ");
  CheckParagraph(page->GetChildAtIndex(1u), "Following paragraph");
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kParagraph,
      1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListTerminatedByOutdent) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Indented item", "Outdented paragraph"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),     // Marker at x = 30
          gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),  // Item text at x = 45
          gfx::RectF(10.0f, 53.0f, 120.0f, 12.0f),  // Outdented at x = 10
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Indented item"}, "• ");
  CheckParagraph(page->GetChildAtIndex(1u), "Outdented paragraph");
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kOutdent, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 0);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListTerminatedByNewListMarker) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // An item in column 1, followed by a marker in column 2 (> 4em to the right).
  // The second marker starts a new list, ending the first with kNewListMarker.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Column 1 item", "•", "Column 2 item"},
                                {
                                    gfx::RectF(30.0f, 100.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 96.0f, 80.0f, 12.0f),
                                    gfx::RectF(330.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(345.0f, 40.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Column 1 item"}, "• ");
  CheckUnorderedList(page->GetChildAtIndex(1u), {"Column 2 item"}, "• ");

  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kNewListMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kPageEnd, 1);
  histogram_tester.ExpectTotalCount("Accessibility.PdfHeuristics.ListEndReason",
                                    2);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListTerminatedByHeaderFooter) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item", "1"}, {
                              gfx::RectF(100.0f, 204.0f, 4.0f, 4.0f),
                              gfx::RectF(115.0f, 200.0f, 100.0f, 12.0f),
                              gfx::RectF(100.0f, 960.0f, 20.0f, 12.0f),
                          });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item"}, "• ");
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(1u)->GetRole());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kHeaderFooter,
      1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListTerminatedByGraphic) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_info_.bounds = gfx::Rect(0, 0, 200, 200);
  chrome_pdf::AccessibilityFormGraphicInfo graphic;
  graphic.bounds = gfx::RectF(50.0f, 60.0f, 100.0f, 40.0f);
  graphic.text_range.index = 2;
  graphic.text_range.count = 1;
  page_objects_.graphics.push_back(graphic);

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Item before graphic", "Graphic text"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),
                                    gfx::RectF(60.0f, 70.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item before graphic"}, "• ");
  EXPECT_EQ(ax::mojom::Role::kFigure, page->GetChildAtIndex(1u)->GetRole());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kGraphic, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListTerminatedByHeading) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1", "•", "Item 2", "Heading", "Body text."},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 57.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 74.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 91.0f, 100.0f, 12.0f),
      },
      {},
      {CreateNormalStyle(), CreateNormalStyle(), CreateNormalStyle(),
       CreateNormalStyle(), CreateBoldStyle(), CreateNormalStyle()});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "• ");
  EXPECT_EQ(ax::mojom::Role::kHeading, page->GetChildAtIndex(1u)->GetRole());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kHeading, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicUnorderedListItemsAcrossLargeGapStayInOneList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1", "•", "Item 2"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),    // Item 1 marker
          gfx::RectF(45.0f, 40.0f, 50.0f, 12.0f),  // Item 1 text
          gfx::RectF(30.0f, 79.0f, 4.0f, 4.0f),    // Item 2 marker (gap = 35)
          gfx::RectF(45.0f, 75.0f, 50.0f, 12.0f),  // Item 2 text
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListMixedMarkerRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1", "• Item 2", "•", "Item 3"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),    // Item 1 marker
          gfx::RectF(45.0f, 40.0f, 50.0f, 12.0f),  // Item 1 text
          gfx::RectF(30.0f, 53.0f, 80.0f, 12.0f),  // Combined "• Item 2"
          gfx::RectF(30.0f, 70.0f, 4.0f, 4.0f),    // Item 3 marker
          gfx::RectF(45.0f, 66.0f, 50.0f, 12.0f),  // Item 3 text
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2", "Item 3"},
                     "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListCombinedRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Preceding paragraph", "• Alpha", "• Beta", "• Gamma"},
      {
          gfx::RectF(30.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 53.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 66.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Preceding paragraph");
  const ui::AXNode* list = page->GetChildAtIndex(1u);
  CheckUnorderedList(list, {"Alpha", "Beta", "Gamma"}, "• ");

  for (size_t i = 0; i < 3; ++i) {
    const ui::AXNode* item = list->GetChildAtIndex(i);
    ASSERT_NE(nullptr, item);
    const ui::AXNode* marker = item->GetChildAtIndex(0u);
    ASSERT_NE(nullptr, marker);
    const ui::AXNode* static_text = item->GetChildAtIndex(1u);
    ASSERT_NE(nullptr, static_text);
    ASSERT_EQ(1u, static_text->GetChildCount());
    const ui::AXNode* inline_text = static_text->GetChildAtIndex(0u);
    ASSERT_NE(nullptr, inline_text);

    EXPECT_EQ(30.0f, marker->data().relative_bounds.bounds.x());
    EXPECT_LT(marker->data().relative_bounds.bounds.width(), 80.0f);
    EXPECT_GT(marker->data().relative_bounds.bounds.width(), 0.0f);
    EXPECT_GT(inline_text->data().relative_bounds.bounds.x(),
              marker->data().relative_bounds.bounds.x());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListCombinedRunWrapsLine) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• First item line 1", "First item line 2", "• Second"},
      {
          gfx::RectF(30.0f, 40.0f, 150.0f, 12.0f),
          gfx::RectF(50.0f, 53.0f, 130.0f, 12.0f),
          gfx::RectF(30.0f, 66.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"First item line 1First item line 2", "Second"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListPrivateUseMarkerNames) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"\uF0B7", "Symbol item", "\uF0A7", "Wingdings item", "●",
       "Black circle item", "\xEF\x82\xB7 Combined item"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),    // U+F0B7 marker
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),  // "Symbol item"
          gfx::RectF(30.0f, 57.0f, 4.0f, 4.0f),    // U+F0A7 marker
          gfx::RectF(45.0f, 53.0f, 80.0f, 12.0f),  // "Wingdings item"
          gfx::RectF(30.0f, 70.0f, 4.0f, 4.0f),    // ● marker
          gfx::RectF(45.0f, 66.0f, 80.0f, 12.0f),  // "Black circle item"
          gfx::RectF(30.0f, 79.0f, 120.0f,
                     12.0f),  // "\xEF\x82\xB7 Combined item"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(
      page->GetChildAtIndex(0u),
      {"Symbol item", "Wingdings item", "Black circle item", "Combined item"},
      {"• ", "▪ ", "● ", "• "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListArrowAndShapeMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"▶", "Item 1", "►", "Item 2", "◆", "Item 3", "◗ Item 4"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 53.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 70.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 66.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"Item 1", "Item 2", "Item 3", "Item 4"},
                     {"▶ ", "► ", "◆ ", "◗ "});
}

// Uses run positions from an Italian LaTeX document, with placeholder text.
//
// LaTeX can draw the grave accent of "È" as its own tiny "`" run. PDFium emits
// it after the rest of its line, and its glyph box ends at the line's top edge,
// so the two don't overlap vertically.
//
// The accent must stay on the first item's line, and the gap to the wrapped
// line must be measured from the line's text, not the accent. Otherwise the
// first item would be split in two.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicListMidLineRaisedDiacriticDoesNotBreakItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 4.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({"• First line of the item text", "`",
                      "wrapped continuation of the item",
                      "• Second item in list", "continuation of second item",
                      "• Third item in list", "continuation of third item"}),
      {gfx::RectF(178.7f, 566.7f, 452.0f, 14.7f),
       // The accent sits mid-line, ending at the first line's top edge.
       gfx::RectF(333.3f, 562.7f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 585.3f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 603.9f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 622.5f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 641.1f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 659.7f, 452.0f, 14.7f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(
      page->GetChildAtIndex(0u),
      {"First line of the item text`wrapped continuation of the item",
       "Second item in listcontinuation of second item",
       "Third item in listcontinuation of third item"});
}

// Same as above for an ordered list. Confirming the list also checks the gap
// after the first item's line, which must not be measured from the accent.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListMidLineRaisedDiacriticDoesNotBreakItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 4.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({"1. First line of the item text", "`",
                      "wrapped continuation of the item",
                      "2. Second item in list", "continuation of second item",
                      "3. Third item in list", "continuation of third item"}),
      {gfx::RectF(178.7f, 566.7f, 452.0f, 14.7f),
       // The accent sits mid-line, ending at the first line's top edge.
       gfx::RectF(333.3f, 562.7f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 585.3f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 603.9f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 622.5f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 641.1f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 659.7f, 452.0f, 14.7f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(
      page->GetChildAtIndex(0u),
      {"First line of the item text`wrapped continuation of the item",
       "Second item in listcontinuation of second item",
       "Third item in listcontinuation of third item"},
      {"1. ", "2. ", "3. "});
}

// Same as above, with wrapped lines indented to line up with the item text
// rather than the number.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListHangingIndentRaisedDiacriticDoesNotBreakItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // "1. " is 30 wide, so item text starts at x = 208.7.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 4.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({"1. First line of the item text", "`",
                      "wrapped continuation of the item",
                      "2. Second item in list", "continuation of second item",
                      "3. Third item in list", "continuation of third item"}),
      {gfx::RectF(178.7f, 566.7f, 452.0f, 14.7f),
       gfx::RectF(333.3f, 562.7f, 4.0f, 4.0f),
       gfx::RectF(208.7f, 585.3f, 422.0f, 14.7f),
       gfx::RectF(178.7f, 603.9f, 452.0f, 14.7f),
       gfx::RectF(208.7f, 622.5f, 422.0f, 14.7f),
       gfx::RectF(178.7f, 641.1f, 452.0f, 14.7f),
       gfx::RectF(208.7f, 659.7f, 422.0f, 14.7f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(
      page->GetChildAtIndex(0u),
      {"First line of the item text`wrapped continuation of the item",
       "Second item in listcontinuation of second item",
       "Third item in listcontinuation of third item"},
      {"1. ", "2. ", "3. "});
}

// Same as above, with the number indented and wrapped lines starting left of
// it at the margin.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListWrapLeftRaisedDiacriticDoesNotBreakItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 4.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({"1. First line of the item text", "`",
                      "wrapped continuation of the item",
                      "2. Second item in list", "continuation of second item",
                      "3. Third item in list", "continuation of third item"}),
      {gfx::RectF(196.7f, 566.7f, 434.0f, 14.7f),
       gfx::RectF(333.3f, 562.7f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 585.3f, 452.0f, 14.7f),
       gfx::RectF(196.7f, 603.9f, 434.0f, 14.7f),
       gfx::RectF(178.7f, 622.5f, 452.0f, 14.7f),
       gfx::RectF(196.7f, 641.1f, 434.0f, 14.7f),
       gfx::RectF(178.7f, 659.7f, 452.0f, 14.7f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(
      page->GetChildAtIndex(0u),
      {"First line of the item text`wrapped continuation of the item",
       "Second item in listcontinuation of second item",
       "Third item in listcontinuation of third item"},
      {"1. ", "2. ", "3. "});
}

// Same as above, with an accent in every item and a paragraph after the list.
// The paragraph gap after the last item's accented line must still end the
// list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListRaisedDiacriticsThenParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 4.0f, 12.0f, 12.0f, 4.0f, 12.0f, 12.0f, 12.0f,
                      4.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"1. First line of the item text", "`",
                      "wrapped continuation of the item",
                      "2. Second item in list", "`",
                      "continuation of second item", "3. Third item in list",
                      "continuation of third item", "`",
                      "A paragraph after the list", "that wraps onto a line"}),
      {gfx::RectF(178.7f, 566.7f, 452.0f, 14.7f),
       gfx::RectF(333.3f, 562.7f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 585.3f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 603.9f, 452.0f, 14.7f),
       gfx::RectF(300.0f, 599.9f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 622.5f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 641.1f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 659.7f, 452.0f, 14.7f),
       // The last item's last line has an accent too.
       gfx::RectF(250.0f, 655.7f, 4.0f, 4.0f),
       gfx::RectF(178.7f, 690.0f, 452.0f, 14.7f),
       gfx::RectF(178.7f, 708.6f, 452.0f, 14.7f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(
      page->GetChildAtIndex(0u),
      {"First line of the item text`wrapped continuation of the item",
       "Second item in list`continuation of second item",
       "Third item in listcontinuation of third item`"},
      {"1. ", "2. ", "3. "});
  CheckParagraph(page->GetChildAtIndex(1u),
                 "A paragraph after the listthat wraps onto a line");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicMidLineBulletNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Home • About • Contact"}, {gfx::RectF(50.0f, 20.0f, 150.0f, 12.0f)});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Home • About • Contact");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Apples"}, {
                           gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                           gfx::RectF(45.0f, 40.0f, 50.0f, 12.0f),
                       });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "•Apples");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListRtlIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1"},
      {
          gfx::RectF(200.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(140.0f, 40.0f, 50.0f, 12.0f),
      },
      {
          chrome_pdf::AccessibilityTextDirection::kNone,
          chrome_pdf::AccessibilityTextDirection::kRightToLeft,
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "•Item 1");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListConsecutiveMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A row of markers with no item text is decorative, not a list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "•", "•"}, {
                           gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                           gfx::RectF(40.0f, 44.0f, 4.0f, 4.0f),
                           gfx::RectF(50.0f, 44.0f, 4.0f, 4.0f),
                       });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "•••");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicUnorderedListConsecutiveMarkersBeforeText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Only a marker directly followed by item text starts a list item, so a line
  // that opens with several markers is not a list item.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "•", "•", "Item 1"}, {
                                     gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                     gfx::RectF(40.0f, 44.0f, 4.0f, 4.0f),
                                     gfx::RectF(50.0f, 44.0f, 4.0f, 4.0f),
                                     gfx::RectF(65.0f, 40.0f, 50.0f, 12.0f),
                                 });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "•••Item 1");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedUnorderedList) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "A", "◦", "A1", "◦", "A2", "•", "B"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),    // Item A marker (x = 30)
          gfx::RectF(45.0f, 40.0f, 50.0f, 12.0f),  // "A"
          gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),    // Item A1 marker (x = 50)
          gfx::RectF(65.0f, 53.0f, 50.0f, 12.0f),  // "A1"
          gfx::RectF(50.0f, 70.0f, 4.0f, 4.0f),    // Item A2 marker (x = 50)
          gfx::RectF(65.0f, 66.0f, 50.0f, 12.0f),  // "A2"
          gfx::RectF(30.0f, 83.0f, 4.0f, 4.0f),    // Item B marker (x = 30)
          gfx::RectF(45.0f, 79.0f, 50.0f, 12.0f),  // "B"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ(ax::mojom::Role::kList, top_list->GetRole());
  EXPECT_EQ("ul",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, top_list->GetChildCount());

  // Item A: [kListMarker, kStaticText "A", kList{A1, A2}]
  const ui::AXNode* item_a = top_list->GetChildAtIndex(0u);
  const ui::AXNode* nested_list = CheckListItemWithNestedList(item_a, "A");
  CheckUnorderedList(nested_list, {"A1", "A2"}, "◦ ");

  // Item B: has no nested list
  CheckListItem(top_list->GetChildAtIndex(1u), "B");

  // A's bounds contain A1 and A2.
  ASSERT_NE(nullptr, nested_list);
  ASSERT_EQ(2u, nested_list->GetChildCount());
  EXPECT_TRUE(item_a->data().relative_bounds.bounds.Contains(
      nested_list->GetChildAtIndex(0u)->data().relative_bounds.bounds));
  EXPECT_TRUE(item_a->data().relative_bounds.bounds.Contains(
      nested_list->GetChildAtIndex(1u)->data().relative_bounds.bounds));
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kUnorderedMarker, 2);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListMaxNestingDepth", 2, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kShallowerMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kPageEnd, 1);
  histogram_tester.ExpectTotalCount("Accessibility.PdfHeuristics.ListEndReason",
                                    2);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedUnorderedListThreeLevels) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Level 1", "◦", "Level 2", "▪", "Level 3", "•", "Level 1 sibling"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(70.0f, 70.0f, 4.0f, 4.0f),
          gfx::RectF(85.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 83.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ(ax::mojom::Role::kList, top_list->GetRole());
  EXPECT_EQ("ul",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, top_list->GetChildCount());

  const ui::AXNode* level_2_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Level 1");
  ASSERT_NE(nullptr, level_2_list);
  ASSERT_EQ(1u, level_2_list->GetChildCount());

  const ui::AXNode* level_3_list = CheckListItemWithNestedList(
      level_2_list->GetChildAtIndex(0u), "Level 2", "◦ ");
  CheckUnorderedList(level_3_list, {"Level 3"}, "▪ ");

  CheckListItem(top_list->GetChildAtIndex(1u), "Level 1 sibling");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedListLatexEnDash) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Embeddings", "–", "2 × seq_len", "– Key, query", "•", "Attention"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(75.0f, 53.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 70.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 87.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 83.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ(ax::mojom::Role::kList, top_list->GetRole());
  EXPECT_EQ("ul",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, top_list->GetChildCount());

  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Embeddings");
  CheckUnorderedList(nested_list, {"2 × seq_len", "Key, query"}, "– ");

  CheckListItem(top_list->GetChildAtIndex(1u), "Attention");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedOnlyMarkerAtTopLevelIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A standalone en dash outside any list is punctuation, not a list item.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"–", "Punctuation at start"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kParagraph, page->GetChildAtIndex(0u)->GetRole());
}

// A nested-only marker indented beyond `kMaxListNestingIndentEm` (e.g. in the
// next column) is not a list marker.
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedOnlyMarkerBeyondNestingRange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The en dash is 300 px right of the bullet, far more than 4 em at 12 pt.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Item", "–", "Dash text"},
                                {
                                    gfx::RectF(30.0f, 100.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 96.0f, 80.0f, 12.0f),
                                    gfx::RectF(330.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(345.0f, 40.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item"});
  CheckParagraph(page->GetChildAtIndex(1u), "–Dash text");
}

// Word's level-2 bullet, a standalone Courier 'o', is named "◦ ".
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedListWordCourierMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo courier_style = CreateNormalStyle();
  courier_style.font_name = "Courier New";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Level 1", "o", "Courier level 2"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(75.0f, 53.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {normal_style, normal_style, courier_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Level 1");
  CheckUnorderedList(nested_list, {"Courier level 2"}, "◦ ");
}

// Word's level-3 bullets, standalone Wingdings characters, are named "▪ ".
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedListWordWingdingsMarker) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Level 1", "ú", "Wingdings level 3"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(75.0f, 53.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {normal_style, normal_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Level 1");
  CheckUnorderedList(nested_list, {"Wingdings level 3"}, "▪ ");
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kUnorderedMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kNestedOnlyMarker, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ListStartReason", 2);
}

// Font-specific markers are ignored at the top level, when combined with text,
// in non-matching fonts, or when consisting of Unicode whitespace.
TEST_F(PdfAccessibilityTreeTest, HeuristicFontMarkersIgnoredWhenInvalid) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo courier_style = CreateNormalStyle();
  courier_style.font_name = "Courier New";
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  // "Item 1" reaches the right edge, so the indented lines after it continue
  // the item rather than starting a paragraph.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"o", "Top-level Courier", "•", "Item 1", "o", "Normal font o",
       "o Combined Courier", "\u00A0", "Wingdings nbsp"},
      {
          gfx::RectF(30.0f, 27.0f, 4.0f, 12.0f),
          gfx::RectF(45.0f, 27.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 110.0f, 12.0f),
          gfx::RectF(60.0f, 53.0f, 4.0f, 12.0f),
          gfx::RectF(75.0f, 53.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 66.0f, 80.0f, 12.0f),
          gfx::RectF(60.0f, 79.0f, 4.0f, 12.0f),
          gfx::RectF(75.0f, 79.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {courier_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, courier_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "oTop-level Courier");
  CheckUnorderedList(
      page->GetChildAtIndex(1u),
      {"Item 1oNormal font oo Combined Courier\u00A0Wingdings nbsp"}, "• ");
}

// Word draws its default bullet as a Wingdings 'l' (●), so a standalone one
// starts a top-level list named "● " instead of "l ".
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelWingdingsBullet) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"l", "Item 1", "l", "Item 2"},
      {
          gfx::RectF(101.0f, 44.0f, 6.0f, 6.0f),
          gfx::RectF(124.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(101.0f, 61.0f, 6.0f, 6.0f),
          gfx::RectF(124.0f, 57.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {wingdings_style, normal_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "● ");
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kUnorderedMarker, 1);
}

// InDesign's Wingdings square bullet may extract as "§" U+00A7.
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelWingdingsSectionSignBullet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "ABCDEF+Wingdings-Regular";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"§", "Item 1", "§", "Item 2"},
      {
          gfx::RectF(30.0f, 44.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {wingdings_style, normal_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "▪ ");
}

// Wingdings private-use code points are mapped by their low byte.
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelWingdingsPrivateUseBullet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"\uF0D8", "Item 1", "\uF0D8", "Item 2"},
      {
          gfx::RectF(30.0f, 44.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {wingdings_style, normal_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "➢ ");
}

// InDesign's Wingdings subsets can extract square bullets as the control
// characters U+0083 and U+0084. Wingdings' round bullet is U+F09F.
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelWingdingsSubsetBullets) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "ABCDEF+Wingdings-Regular";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"\xC2\x83", "Item 1", "\xC2\x84", "Item 2", "\uF09F", "Item 3"},
      {
          gfx::RectF(30.0f, 44.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 78.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 74.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {wingdings_style, normal_style, wingdings_style, normal_style,
       wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2", "Item 3"},
                     {"▪ ", "▪ ", "• "});
}

// The Symbol font's bullet, extracted as "·" U+00B7, is named "• ".
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelSymbolBullet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo symbol_style = CreateNormalStyle();
  symbol_style.font_name = "SymbolMT";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"·", "Item 1", "·", "Item 2"},
      {
          gfx::RectF(30.0f, 44.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 6.0f, 6.0f),
          gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {symbol_style, normal_style, symbol_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"}, "• ");
}

// Other Symbol characters, such as Greek letters, are not bullets, even η
// U+03B7, which shares the low byte of the Symbol bullet glyph. Wingdings
// bullets combined with text in one run are not markers.
TEST_F(PdfAccessibilityTreeTest, HeuristicSymbolFontMarkersIgnoredWhenInvalid) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo symbol_style = CreateNormalStyle();
  symbol_style.font_name = "Symbol";
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"α", "is the angle", "η", "is the efficiency", "l Combined Wingdings"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 120.0f, 12.0f),
          gfx::RectF(30.0f, 60.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 60.0f, 170.0f, 12.0f),
          gfx::RectF(30.0f, 80.0f, 200.0f, 12.0f),
      },
      /*directions=*/{},
      {symbol_style, normal_style, symbol_style, normal_style,
       wingdings_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "αis the angle");
  CheckParagraph(page->GetChildAtIndex(1u), "ηis the efficiency");
  CheckParagraph(page->GetChildAtIndex(2u), "l Combined Wingdings");
}

// Wingdings icons that are not common bullets, such as '*' (✉) and '(' (☎),
// don't start a top-level list.
TEST_F(PdfAccessibilityTreeTest, HeuristicTopLevelWingdingsIconIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo wingdings_style = CreateNormalStyle();
  wingdings_style.font_name = "Wingdings";

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"*", "name@example.com", "(", "555 1234"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 160.0f, 12.0f),
          gfx::RectF(30.0f, 60.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 60.0f, 80.0f, 12.0f),
      },
      /*directions=*/{},
      {wingdings_style, normal_style, wingdings_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "*name@example.com");
  CheckParagraph(page->GetChildAtIndex(1u), "(555 1234");
}

// Like `HeuristicNestedUnorderedListSmallMarkerFont`, but for a nested-only
// marker, whose nesting range is checked during classification.
// A wrapped line that starts with "– " lines up with the item's text, so it
// stays in the item. A nested-only marker further right still nests.
TEST_F(PdfAccessibilityTreeTest, HeuristicWrappedLineStartingWithEnDash) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Each test char is 10 px wide, so the item text after "• " starts at x = 50.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"• Pages 10", "– 20 are blank", "– Nested"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 100.0f, 12.0f),
                                    gfx::RectF(50.0f, 53.0f, 140.0f, 12.0f),
                                    gfx::RectF(65.0f, 66.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(1u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Pages 10– 20 are blank");
  CheckUnorderedList(nested_list, {"Nested"}, "– ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedOnlyMarkerSmallFont) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The en dash is indented 30 px: more than 4 em at the 6 pt marker size, but
  // less than 4 em at the 12 pt text size.
  const std::vector<std::string> words = {"•", "Parent", "–", "Child"};
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 12.0f, 6.0f, 12.0f},
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(words.size(),
                                                          CreateNormalStyle()),
      MakeCharVector(words),
      /*bounds=*/
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 57.0f, 2.0f, 2.0f),
          gfx::RectF(75.0f, 53.0f, 60.0f, 12.0f),
      });

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(1u, top_list->GetChildCount());
  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Parent");
  CheckUnorderedList(nested_list, {"Child"}, "– ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicNestedListIndentRequiresPixelFontSize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 12pt item text has a 4em nesting limit of 64px (not 48px). A sublist
  // indented 56px from the parent marker nests under it.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Parent", "–", "Child"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
                                    gfx::RectF(86.0f, 57.0f, 4.0f, 4.0f),
                                    gfx::RectF(101.0f, 53.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(1u, top_list->GetChildCount());
  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Parent");
  CheckUnorderedList(nested_list, {"Child"}, "– ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedUnorderedListWrappedChild) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1", "◦", "Nested line 1", "Nested line 2"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 50.0f, 12.0f),
          gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 53.0f, 80.0f, 12.0f),
          gfx::RectF(65.0f, 66.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(1u, top_list->GetChildCount());

  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Item 1");
  CheckUnorderedList(nested_list, {"Nested line 1Nested line 2"}, "◦ ");
}

// Nesting follows marker indentation only, so glyph changes at the same indent
// stay siblings.
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedUnorderedListMixedMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Produce", "◦", "Fruit", "▪", "Apples",
                                 "‣", "Veggies", "⁃", "Dairy"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
                                    gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),
                                    gfx::RectF(65.0f, 53.0f, 60.0f, 12.0f),
                                    gfx::RectF(70.0f, 70.0f, 4.0f, 4.0f),
                                    gfx::RectF(85.0f, 66.0f, 60.0f, 12.0f),
                                    gfx::RectF(50.0f, 83.0f, 4.0f, 4.0f),
                                    gfx::RectF(65.0f, 79.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 96.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 92.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());

  const ui::AXNode* produce_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Produce");
  ASSERT_NE(nullptr, produce_list);
  ASSERT_EQ(2u, produce_list->GetChildCount());
  const ui::AXNode* fruit_list = CheckListItemWithNestedList(
      produce_list->GetChildAtIndex(0u), "Fruit", "◦ ");
  CheckUnorderedList(fruit_list, {"Apples"}, "▪ ");
  CheckListItem(produce_list->GetChildAtIndex(1u), "Veggies", "‣ ");

  CheckListItem(top_list->GetChildAtIndex(1u), "Dairy", "⁃ ");
}

// Nesting is measured in the item text's font size, so a small standalone
// marker does not shrink the maximum nesting indent.
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedUnorderedListSmallMarkerFont) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The nested marker is indented 30 px: more than 4 em at the 6 pt marker
  // size, but less than 4 em at the 12 pt text size.
  const std::vector<std::string> words = {"•",     "Parent", "•",
                                          "Child", "•",      "Sibling"};
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{6.0f, 12.0f, 6.0f, 12.0f, 6.0f, 12.0f},
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(words.size(),
                                                          CreateNormalStyle()),
      MakeCharVector(words),
      /*bounds=*/
      {
          gfx::RectF(30.0f, 44.0f, 2.0f, 2.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 57.0f, 2.0f, 2.0f),
          gfx::RectF(75.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 70.0f, 2.0f, 2.0f),
          gfx::RectF(45.0f, 66.0f, 60.0f, 12.0f),
      });

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());

  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(top_list->GetChildAtIndex(0u), "Parent");
  CheckUnorderedList(nested_list, {"Child"});
  CheckListItem(top_list->GetChildAtIndex(1u), "Sibling");
}

// Bullets in the middle of a line stay in the item's text rather than starting
// nested items.
TEST_F(PdfAccessibilityTreeTest, HeuristicNestedListIgnoresMidLineMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Food:", "•", "Apple", "•", "Orange"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 30.0f, 12.0f),
                                    gfx::RectF(80.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(90.0f, 40.0f, 30.0f, 12.0f),
                                    gfx::RectF(125.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(135.0f, 40.0f, 30.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Food:•Apple•Orange"});
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicUnorderedListColumnJumpStartsNewList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // An item at x = 30, then a marker at x = 330 (> 4 em at 12 pt), after an
  // upward jump in y. The lists are in different columns, so they keep stream
  // order.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Column 1 item", "•", "Column 2 item"},
                                {
                                    gfx::RectF(30.0f, 100.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 96.0f, 80.0f, 12.0f),
                                    gfx::RectF(330.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(345.0f, 40.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Column 1 item"}, "• ");
  CheckUnorderedList(page->GetChildAtIndex(1u), {"Column 2 item"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicUnorderedListOutdentBeyondFirstMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // First marker at x = 50, second marker at x = 30 with a wrapped line at
  // x = 40 (left of the first marker, but right of the second marker).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "First item", "•", "Second item", "wrapped line"},
      {
          gfx::RectF(50.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 57.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(40.0f, 66.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"First item", "Second itemwrapped line"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNestedListMarkerInGraphicIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_info_.bounds = gfx::Rect(0, 0, 200, 200);
  chrome_pdf::AccessibilityFormGraphicInfo graphic;
  graphic.bounds = gfx::RectF(50.0f, 60.0f, 100.0f, 40.0f);
  graphic.text_range.index = 2;
  graphic.text_range.count = 1;
  page_objects_.graphics.push_back(graphic);

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Item before graphic", "• Plataformas"},
                                {
                                    gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 40.0f, 100.0f, 12.0f),
                                    gfx::RectF(60.0f, 70.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item before graphic"}, "• ");
  const ui::AXNode* figure = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, figure);
  EXPECT_EQ(ax::mojom::Role::kFigure, figure->GetRole());
  ASSERT_EQ(1u, figure->GetChildCount());
  EXPECT_EQ("• Plataformas", figure->GetChildAtIndex(0u)->GetStringAttribute(
                                 ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListAfterParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A paragraph followed by a list marker on the next line with normal line
  // spacing (13 px line pitch, below paragraph spacing threshold).
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Intro paragraph", "•", "List item 1"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 100.0f, 12.0f),
                                    gfx::RectF(30.0f, 57.0f, 4.0f, 4.0f),
                                    gfx::RectF(45.0f, 53.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, paragraph);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph->GetRole());
  ASSERT_EQ(1u, paragraph->GetChildCount());
  EXPECT_EQ("Intro paragraph",
            paragraph->GetChildAtIndex(0u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));

  CheckUnorderedList(page->GetChildAtIndex(1u), {"List item 1"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedList) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "First item", "2.", "Second item", "3.", "Third item"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 57.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 74.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 74.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"First item", "Second item", "Third item"},
                   {"1. ", "2. ", "3. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kDecimalStartsAtOne, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TopLevelOrderedListItemCount", 3, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListCombinedRuns) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First", "2. Second"}, {
                                     gfx::RectF(30.0f, 40.0f, 80.0f, 12.0f),
                                     gfx::RectF(30.0f, 57.0f, 80.0f, 12.0f),
                                 });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"1. ", "2. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 120, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListCombinedAfterParagraph) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Normal line spacing after the paragraph, so only the list boundary check
  // can break it. The list starts above 1 and needs lookahead confirmation.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro paragraph", "5. Item E", "6. Item F", "7. Item G"},
      {
          gfx::RectF(30.0f, 40.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro paragraph");
  CheckOrderedList(page->GetChildAtIndex(1u), {"Item E", "Item F", "Item G"},
                   {"5. ", "6. ", "7. "});
  // `BreakParagraph()` and `CreateBlockLevelNode()` both check "5.", but it is
  // recorded once.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListCombinedMultiDigitMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "9." is confirmed by "10.", across the change in digit count.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"9. Nine", "10. Ten", "11. Eleven"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 53.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 66.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  CheckOrderedList(list, {"Nine", "Ten", "Eleven"}, {"9. ", "10. ", "11. "});

  // Each char is 10px wide. The marker spans its digits and delimiter, and the
  // item text starts after the marker and its trailing space.
  constexpr std::array<float, 3> kExpectedMarkerWidths = {20.0f, 30.0f, 30.0f};
  for (size_t i = 0; i < kExpectedMarkerWidths.size(); ++i) {
    SCOPED_TRACE(i);
    const ui::AXNode* item = list->GetChildAtIndex(i);
    ASSERT_NE(nullptr, item);
    const gfx::RectF& marker_bounds =
        item->GetChildAtIndex(0u)->data().relative_bounds.bounds;
    EXPECT_EQ(30.0f, marker_bounds.x());
    EXPECT_EQ(kExpectedMarkerWidths[i], marker_bounds.width());
    const ui::AXNode* static_text = item->GetChildAtIndex(1u);
    ASSERT_EQ(1u, static_text->GetChildCount());
    EXPECT_EQ(
        marker_bounds.right() + 10.0f,
        static_text->GetChildAtIndex(0u)->data().relative_bounds.bounds.x());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListCombinedRunWrapsLine) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Item 1 wraps onto a second line, so lookahead must scan past it to find
  // "2." and confirm the list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First item line 1", "First item line 2", "2. Second"},
      {
          gfx::RectF(30.0f, 40.0f, 200.0f, 12.0f),
          gfx::RectF(60.0f, 53.0f, 170.0f, 12.0f),
          gfx::RectF(30.0f, 66.0f, 90.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"First item line 1First item line 2", "Second"},
                   {"1. ", "2. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 1, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListCombinedDotParenDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.) First", "2.) Second"}, {
                                       gfx::RectF(30.0f, 40.0f, 90.0f, 12.0f),
                                       gfx::RectF(30.0f, 57.0f, 100.0f, 12.0f),
                                   });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"1.) ", "2.) "});
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListCombinedWithoutTextNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A marker followed only by punctuation is not a list item.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. ------", "2. ------"}, {
                                      gfx::RectF(30.0f, 40.0f, 90.0f, 12.0f),
                                      gfx::RectF(30.0f, 53.0f, 90.0f, 12.0f),
                                  });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1. ------2. ------");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListParenDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1)", "Item 1", "2)", "Item 2"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 57.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"},
                   {"1) ", "2) "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListDotParenDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.)", "Item 1", "2.)", "Item 2"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 12.0f, 12.0f),
                                    gfx::RectF(47.0f, 40.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 57.0f, 12.0f, 12.0f),
                                    gfx::RectF(47.0f, 57.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"},
                   {"1.) ", "2.) "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListParenColonDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1):", "Item 1", "2):", "Item 2"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 12.0f, 12.0f),
                                    gfx::RectF(47.0f, 40.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 57.0f, 12.0f, 12.0f),
                                    gfx::RectF(47.0f, 57.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"},
                   {"1): ", "2): "});
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListOrdinalIndicatorDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1º", "Texto", "2º", "Texto"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 57.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 57.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Texto", "Texto"},
                   {"1º ", "2º "});
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListDotOrdinalIndicatorDelimiter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.º Texto", "2.º Texto"}, {
                                      gfx::RectF(30.0f, 40.0f, 90.0f, 12.0f),
                                      gfx::RectF(30.0f, 57.0f, 90.0f, 12.0f),
                                  });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Texto", "Texto"},
                   {"1.º ", "2.º "});
}

// A date with a degree-sign ordinal (e.g. "1° agosto") is not a list without a
// following "2°" marker.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListDegreeDateNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1° agosto 2023", "La reunión tuvo lugar."},
                                {
                                    gfx::RectF(30.0f, 40.0f, 140.0f, 12.0f),
                                    gfx::RectF(30.0f, 53.0f, 220.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u),
                 "1° agosto 2023La reunión tuvo lugar.");
}

// Parenthesized markers with wrapped lines returning to the margin, as in
// legal text.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListParenthesizedMarkers) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"(1) Item one start", "Item one continuation at margin",
       "(2) Item two start", "Item two continuation at margin",
       "(3) Item three start", "Item three continuation at margin"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 80.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 95.0f, 120.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item one startItem one continuation at margin",
                    "Item two startItem two continuation at margin",
                    "Item three startItem three continuation at margin"},
                   {"(1) ", "(2) ", "(3) "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kDecimalStartsAtOne, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListParenthesizedStartsAboveOne) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"(2)", "Item B", "(3)", "Item C"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 30.0f, 12.0f),
                                    gfx::RectF(65.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 30.0f, 12.0f),
                                    gfx::RectF(65.0f, 35.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item B", "Item C"},
                   {"(2) ", "(3) "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kDecimalStartsAboveOne, 1);
}

// A lone "(1)", such as an equation number, needs "(2)" to confirm a list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListUnconfirmedParenthesizedMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"(1)", "Something", "Normal paragraph line 1.",
                                 "Normal paragraph line 2."},
                                {
                                    gfx::RectF(30.0f, 20.0f, 30.0f, 12.0f),
                                    gfx::RectF(65.0f, 20.0f, 65.0f, 12.0f),
                                    gfx::RectF(30.0f, 50.0f, 120.0f, 12.0f),
                                    gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "(1)Something");
  CheckParagraph(page->GetChildAtIndex(1u), "Normal paragraph line 1.");
  CheckParagraph(page->GetChildAtIndex(2u), "Normal paragraph line 2.");
}

// "(1)" doesn't continue a "1." list at the same indent.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListParenthesizedAfterDecimalStartsNewList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item A", "2.", "Item B", "(1)", "Item C", "(2)", "Item D"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 30.0f, 12.0f),
          gfx::RectF(65.0f, 50.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 30.0f, 12.0f),
          gfx::RectF(65.0f, 65.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item A", "Item B"},
                   {"1. ", "2. "});
  CheckOrderedList(page->GetChildAtIndex(1u), {"Item C", "Item D"},
                   {"(1) ", "(2) "});
}

// Indented "(1)" items nest under a "1." item, and "2." resumes the outer list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListParenthesizedNestedInDecimal) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "1." is confirmed by "2." past the "(N)" lines, which are scanned like item
  // text, so they use tight line spacing to avoid a paragraph gap after "1.".
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item 1", "(1)", "Subitem 1", "(2)", "Subitem 2", "2.", "Item 2"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 53.0f, 30.0f, 12.0f),
          gfx::RectF(85.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 66.0f, 30.0f, 12.0f),
          gfx::RectF(85.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item 1", "1. ", "ol");
  CheckOrderedList(nested_list, {"Subitem 1", "Subitem 2"}, {"(1) ", "(2) "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item 2", "2. ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListMalformedParenthesizedMarkersNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"(1 Item one", "(2 Item two", "(1). Item one", "(2). Item two"},
      {
          gfx::RectF(30.0f, 20.0f, 110.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 110.0f, 12.0f),
          gfx::RectF(30.0f, 70.0f, 130.0f, 12.0f),
          gfx::RectF(30.0f, 83.0f, 130.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "(1 Item one(2 Item two");
  CheckParagraph(page->GetChildAtIndex(1u), "(1). Item one(2). Item two");
}

// A wrapped line starting with "(2)" stays in a "1." item.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListWrappedLineStartingWithParenthesizedNumber) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Each test char is 10 px wide, so the item text after "1. " starts at x =
  // 60.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. See section", "(2) for details", "2. Second"},
      {
          gfx::RectF(30.0f, 20.0f, 140.0f, 12.0f),
          gfx::RectF(60.0f, 33.0f, 150.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 90.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"See section(2) for details", "Second"}, {"1. ", "2. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerAlphaMarkers) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"a)", "Item A", "b)", "Item B", "c)", "Item C"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item A", "Item B", "Item C"},
                   {"a) ", "b) ", "c) "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerAlphaStartsAtA, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListParenthesizedLowerAlphaMarkers) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"(a) First", "(b) Second"}, {
                                       gfx::RectF(30.0f, 40.0f, 90.0f, 12.0f),
                                       gfx::RectF(30.0f, 57.0f, 100.0f, 12.0f),
                                   });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"(a) ", "(b) "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerAlphaStartsAtA, 1);
}

// Indented "a." items nest under "1." items, and "2." resumes the outer list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerAlphaNestedInDecimal) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Tight line spacing keeps the "a." line from looking like a paragraph gap
  // while "2." confirms "1.".
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item 1", "a.", "Subitem A", "b.", "Subitem B", "2.", "Item 2"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 53.0f, 20.0f, 12.0f),
          gfx::RectF(75.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 66.0f, 20.0f, 12.0f),
          gfx::RectF(75.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item 1", "1. ", "ol");
  CheckOrderedList(nested_list, {"Subitem A", "Subitem B"}, {"a. ", "b. "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item 2", "2. ");
}

// "a." doesn't continue a "1." list at the same indent.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerAlphaAfterDecimalStartsNewList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item 1", "2.", "Item 2", "a.", "Item A", "b.", "Item B"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 65.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item 1", "Item 2"},
                   {"1. ", "2. "});
  CheckOrderedList(page->GetChildAtIndex(1u), {"Item A", "Item B"},
                   {"a. ", "b. "});
}

// "i." after "h." is a letter, not a Roman numeral. A list may start above "a".
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerAlphaContinuesPastH) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"h.", "Item H", "i.", "Item I", "j.", "Item J"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item H", "Item I", "Item J"},
                   {"h. ", "i. ", "j. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerAlphaStartsAboveA, 1);
}

// A new list starting at "x." is lettered, since "x" would start partway
// through a Roman numeral list.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerAlphaStartsAtX) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"x.", "Item X", "y.", "Item Y", "z.", "Item Z"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item X", "Item Y", "Item Z"},
                   {"x. ", "y. ", "z. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerAlphaStartsAboveA, 1);
}

// A list starting at "i." is lettered when "j." follows, e.g. when a lettered
// list continues at the top of a new page.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerAlphaStartsAtI) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"i.", "Item I", "j.", "Item J", "k.", "Item K"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item I", "Item J", "Item K"},
                   {"i. ", "j. ", "k. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerAlphaStartsAboveA, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

// A lone letter followed by a period (e.g. "v." in a case name) needs the next
// letter to confirm a list, and abbreviations such as "e.g." aren't markers.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLetterAbbreviationsNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"v. Wade was decided", "e.g. in that case", "i.e. not a list"},
      {
          gfx::RectF(30.0f, 20.0f, 190.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 170.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 170.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u),
                 "v. Wade was decidede.g. in that casei.e. not a list");
}

// Uppercase letter markers are ambiguous with initials, so they're ignored.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListUpperAlphaNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"A.", "Founded", "B.", "Expanded"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kList, page->GetChildAtIndex(i)->GetRole());
  }
}

// A wrapped line starting with "a)" stays in a "1." item.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListWrappedLineStartingWithLetterMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Each test char is 10 px wide, so the item text after "1. " starts at x =
  // 60.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. See clause", "a) for details", "2. Second"},
      {
          gfx::RectF(30.0f, 20.0f, 130.0f, 12.0f),
          gfx::RectF(60.0f, 33.0f, 140.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 90.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"See clausea) for details", "Second"}, {"1. ", "2. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerRomanMarkers) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"i.", "Item i", "ii.", "Item ii", "iii.",
                                 "Item iii", "iv.", "Item iv", "v.", "Item v"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 65.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 65.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 80.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 80.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item i", "Item ii", "Item iii", "Item iv", "Item v"},
                   {"i. ", "ii. ", "iii. ", "iv. ", "v. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAtI, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListParenthesizedLowerRomanMarkers) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"(i) First", "(ii) Second"}, {
                                        gfx::RectF(30.0f, 40.0f, 90.0f, 12.0f),
                                        gfx::RectF(30.0f, 57.0f, 110.0f, 12.0f),
                                    });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"(i) ", "(ii) "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAtI, 1);
}

// Indented "(i)" items nest under "1." items, and "2." resumes the outer list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanNestedInDecimal) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.", "Item 1", "(i)", "Subitem i", "(ii)",
                                 "Subitem ii", "2.", "Item 2"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
                                    gfx::RectF(50.0f, 53.0f, 20.0f, 12.0f),
                                    gfx::RectF(75.0f, 53.0f, 60.0f, 12.0f),
                                    gfx::RectF(50.0f, 66.0f, 20.0f, 12.0f),
                                    gfx::RectF(75.0f, 66.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 79.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 79.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item 1", "1. ", "ol");
  CheckOrderedList(nested_list, {"Subitem i", "Subitem ii"}, {"(i) ", "(ii) "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item 2", "2. ");
}

// Indented "(i)" items nest under "(a)" items as Roman numerals, since they
// don't line up with "(a)".
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanNestedInLowerAlpha) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"(a)", "Item a", "(i)", "Subitem i", "(ii)",
                                 "Subitem ii", "(b)", "Item b"},
                                {
                                    gfx::RectF(30.0f, 40.0f, 15.0f, 12.0f),
                                    gfx::RectF(50.0f, 40.0f, 60.0f, 12.0f),
                                    gfx::RectF(55.0f, 53.0f, 15.0f, 12.0f),
                                    gfx::RectF(75.0f, 53.0f, 60.0f, 12.0f),
                                    gfx::RectF(55.0f, 66.0f, 15.0f, 12.0f),
                                    gfx::RectF(75.0f, 66.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 79.0f, 15.0f, 12.0f),
                                    gfx::RectF(50.0f, 79.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item a", "(a) ", "ol");
  CheckOrderedList(nested_list, {"Subitem i", "Subitem ii"}, {"(i) ", "(ii) "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item b", "(b) ");
}

// Indented "i." items nest under "h." as Roman numerals, and "i." in line with
// "h." resumes the outer list as a letter.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerRomanNestedUnderH) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"h.", "Item H", "i.", "Subitem i", "ii.", "Subitem ii", "i.", "Item I"},
      {
          gfx::RectF(30.0f, 40.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 53.0f, 20.0f, 12.0f),
          gfx::RectF(85.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 66.0f, 20.0f, 12.0f),
          gfx::RectF(85.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item H", "h. ", "ol");
  CheckOrderedList(nested_list, {"Subitem i", "Subitem ii"}, {"i. ", "ii. "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item I", "i. ");
}

// "v." after "iv." is a Roman numeral, not a letter. A list may start above
// "i".
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanContinuesPastIV) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"iv.", "Item iv", "v.", "Item v", "vi.", "Item vi"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item iv", "Item v", "Item vi"},
                   {"iv. ", "v. ", "vi. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAboveI, 1);
}

// A list starting at "v." is Roman when "vi." follows, e.g. when a Roman list
// continues at the top of a new page.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerRomanStartsAtV) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"v.", "Item v", "vi.", "Item vi", "vii.", "Item vii"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item v", "Item vi", "Item vii"},
                   {"v. ", "vi. ", "vii. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAboveI, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

// A list starting at "x." is Roman when "xi." follows.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerRomanStartsAtX) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"x.", "Item x", "xi.", "Item xi", "xii.", "Item xii"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item x", "Item xi", "Item xii"},
                   {"x. ", "xi. ", "xii. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAboveI, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

// The letter "v." reads the Roman list below it as item text and reaches the
// lookahead limit. The lookahead histogram records the Roman retry instead,
// which confirms the list on the next line.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanStartsAtVRecordsRetryLookahead) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "vi." is followed by 15 lines of its item text, so the letter "v." scans
  // 16 lines without finding "w.".
  std::vector<std::string> texts = {"v.", "Item v", "vi.", "Item vi"};
  std::vector<gfx::RectF> bounds = {gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f)};
  for (int i = 2; i <= 16; ++i) {
    texts.push_back("Line");
    bounds.emplace_back(55.0f, 20.0f + i * 15.0f, 60.0f, 12.0f);
  }

  const ui::AXNode* page = SetUpUniformHeuristicPage(texts, bounds);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  const ui::AXNode* list = page->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  EXPECT_EQ(2u, list->GetChildCount());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kLowerRomanStartsAboveI, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

// "x." after "ix." is a Roman numeral, not a letter, and numerals past ten
// continue the list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanContinuesPastIX) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"viii.", "Item viii", "ix.", "Item ix", "x.",
                                 "Item x", "xi.", "Item xi"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 33.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 33.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 46.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 46.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 59.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 59.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item viii", "Item ix", "Item x", "Item xi"},
                   {"viii. ", "ix. ", "x. ", "xi. "});
}

// "v." after a lettered sublist follows the Roman list it lines up with, not
// the innermost lettered list.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanWithLowerAlphaSublist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"iv.", "Item iv", "a.", "Subitem A", "b.", "Subitem B", "v.", "Item v"},
      {
          gfx::RectF(30.0f, 40.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 53.0f, 20.0f, 12.0f),
          gfx::RectF(85.0f, 53.0f, 60.0f, 12.0f),
          gfx::RectF(60.0f, 66.0f, 20.0f, 12.0f),
          gfx::RectF(85.0f, 66.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 79.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 79.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  ASSERT_EQ(2u, top_list->GetChildCount());
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item iv", "iv. ", "ol");
  CheckOrderedList(nested_list, {"Subitem A", "Subitem B"}, {"a. ", "b. "});
  CheckListItem(top_list->GetChildAtIndex(1u), "Item v", "v. ");
}

// Non-standard numerals aren't markers, and a lone "vi." needs "vii." to
// confirm a list.
TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLowerRomanNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"iiii. Not a list", "vx. Not a list", "vi. Not a list"},
      {
          gfx::RectF(30.0f, 20.0f, 160.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 140.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 140.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u),
                 "iiii. Not a listvx. Not a listvi. Not a list");
}

// An out-of-sequence Roman numeral ends the item instead of being absorbed as
// wrapped text, like "4." after "2.".
TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLowerRomanOutOfSequenceEndsItem) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"i.", "Item i", "ii.", "Item ii", "iv.", "Item iv"},
      {
          gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 33.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 20.0f, 12.0f),
          gfx::RectF(55.0f, 46.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item i", "Item ii"},
                   {"i. ", "ii. "});
  CheckParagraph(page->GetChildAtIndex(1u), "iv.Item iv");
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kOutOfSequenceMarker, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListThreeDigitMarkers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"99.", "Item A", "100.", "Item B", "101.", "Item C"},
      {
          gfx::RectF(30.0f, 20.0f, 15.0f, 12.0f),
          gfx::RectF(50.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 15.0f, 12.0f),
          gfx::RectF(50.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 15.0f, 12.0f),
          gfx::RectF(50.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item A", "Item B", "Item C"},
                   {"99. ", "100. ", "101. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListFourDigitNumbersNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Sequential years are not list markers.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"2023.", "Founded", "2024.", "Expanded"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "2023.Founded");
  CheckParagraph(page->GetChildAtIndex(1u), "2024.Expanded");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListDecimalNumbersNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Decimals are not list markers, whether in one run ("3.14") or split into
  // "3." and "14" runs.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"3.14", "is pi.", "3.", "14", "is pi."},
                                {
                                    gfx::RectF(30.0f, 20.0f, 20.0f, 12.0f),
                                    gfx::RectF(55.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
                                    gfx::RectF(40.0f, 35.0f, 10.0f, 12.0f),
                                    gfx::RectF(55.0f, 35.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "3.14is pi.");
  CheckParagraph(page->GetChildAtIndex(1u), "3.14is pi.");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListNestedInUnordered) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item", "1.", "Subitem 1", "2.", "Subitem 2"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 80.0f, 12.0f),
          gfx::RectF(50.0f, 57.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 57.0f, 80.0f, 12.0f),
          gfx::RectF(50.0f, 74.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 74.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ(ax::mojom::Role::kList, top_list->GetRole());
  EXPECT_EQ("ul",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(1u, top_list->GetChildCount());

  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Item", "• ", "ol");
  CheckOrderedList(nested_list, {"Subitem 1", "Subitem 2"}, {"1. ", "2. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListResumesAfterSublist) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item 1", "2.", "Item 2", "1.", "Subitem 1", "2.", "Subitem 2",
       "3.", "Item 3"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 57.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 57.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 74.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 74.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 91.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 91.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 108.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 108.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ(ax::mojom::Role::kList, top_list->GetRole());
  EXPECT_EQ("ol",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(3u, top_list->GetChildCount());

  CheckListItem(top_list->GetChildAtIndex(0u), "Item 1", "1. ");
  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(1u), "Item 2", "2. ", "ol");
  CheckOrderedList(nested_list, {"Subitem 1", "Subitem 2"}, {"1. ", "2. "});
  CheckListItem(top_list->GetChildAtIndex(2u), "Item 3", "3. ");
  // One sample each for the top-level list and the sublist.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 2);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListTypeChangeStartsNewList) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Bullet 1", "•", "Bullet 2", "1.", "Ordered 1", "2.", "Ordered 2"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 61.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 57.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 74.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 74.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 91.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 91.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Bullet 1", "Bullet 2"}, "• ");
  CheckOrderedList(page->GetChildAtIndex(1u), {"Ordered 1", "Ordered 2"},
                   {"1. ", "2. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 0, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListNestedInOrdered) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 1. Numbers
  //    ○ 1
  //    ○ 2
  //    ○ 3
  // 2. Fruits
  //
  // Body
  //
  // The trailing paragraph gives the page enough lines to measure its typical
  // line spacing, so the sublist isn't mistaken for a paragraph gap.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Numbers", "○", "1", "○", "2", "○", "3", "2.", "Fruits", "Body"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 61.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 57.0f, 6.0f, 12.0f),
          gfx::RectF(50.0f, 78.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 74.0f, 6.0f, 12.0f),
          gfx::RectF(50.0f, 95.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 91.0f, 6.0f, 12.0f),
          gfx::RectF(30.0f, 108.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 108.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 142.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ("ol",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, top_list->GetChildCount());

  const ui::AXNode* nested_list = CheckListItemWithNestedList(
      top_list->GetChildAtIndex(0u), "Numbers", "1. ", "ul");
  CheckUnorderedList(nested_list, {"1", "2", "3"}, "○ ");
  CheckListItem(top_list->GetChildAtIndex(1u), "Fruits", "2. ");
  CheckParagraph(page->GetChildAtIndex(1u), "Body");
  // Recorded when "Body" ends the list, not at the end of the page.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListMaxNestingDepth", 2, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListTypeChangeStartsNewSublist) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 1. Item 1
  // 2. Item 2
  //    • Bullet A
  //    • Bullet B
  //    1. Subitem 1
  //    2. Subitem 2
  // 3. Item 3
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item 1", "2.", "Item 2", "•", "Bullet A", "•", "Bullet B", "1.",
       "Subitem 1", "2.", "Subitem 2", "3.", "Item 3"},
      {
          gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 57.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 57.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 78.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 74.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 95.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 91.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 108.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 108.0f, 60.0f, 12.0f),
          gfx::RectF(50.0f, 125.0f, 10.0f, 12.0f),
          gfx::RectF(65.0f, 125.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 142.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 142.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* top_list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, top_list);
  EXPECT_EQ("ol",
            top_list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(3u, top_list->GetChildCount());
  CheckListItem(top_list->GetChildAtIndex(0u), "Item 1", "1. ");
  CheckListItem(top_list->GetChildAtIndex(2u), "Item 3", "3. ");

  // Item 2 holds the bulleted sublist followed by a separate ordered sublist.
  const ui::AXNode* item = top_list->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, item);
  ASSERT_EQ(4u, item->GetChildCount());
  EXPECT_EQ("Item 2", item->GetChildAtIndex(1u)->GetStringAttribute(
                          ax::mojom::StringAttribute::kName));
  CheckUnorderedList(item->GetChildAtIndex(2u), {"Bullet A", "Bullet B"});
  CheckOrderedList(item->GetChildAtIndex(3u), {"Subitem 1", "Subitem 2"},
                   {"1. ", "2. "});

  // The replaced bulleted sublist still records its metrics.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.NestedUnorderedListItemCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.NestedOrderedListItemCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TopLevelOrderedListItemCount", 3, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kNewListMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kShallowerMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kPageEnd, 1);
  histogram_tester.ExpectTotalCount("Accessibility.PdfHeuristics.ListEndReason",
                                    3);
  // Items within each list have equal lengths.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 100, 3);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListWithNestedLink) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 20.0f, 100.0f, 40.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 3});
  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/1,
      gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 1, .count = 1});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First item", "part two", "part three", "2. Second item"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f),
          gfx::RectF(50.0f, 48.0f, 90.0f, 12.0f),
          gfx::RectF(50.0f, 62.0f, 100.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  EXPECT_EQ("ol",
            list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, list->GetChildCount());

  const ui::AXNode* item1 = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item1);
  EXPECT_EQ(ax::mojom::Role::kListItem, item1->GetRole());
  ASSERT_EQ(3u, item1->GetChildCount());
  CheckListMarker(item1->GetChildAtIndex(0u), "1. ");
  EXPECT_EQ(ax::mojom::Role::kLink, item1->GetChildAtIndex(1u)->GetRole());
  const ui::AXNode* inner_link_node = item1->GetChildAtIndex(2u);
  EXPECT_EQ(ax::mojom::Role::kLink, inner_link_node->GetRole());
  EXPECT_EQ("part two", inner_link_node->GetStringAttribute(
                            ax::mojom::StringAttribute::kName));

  CheckListItem(list->GetChildAtIndex(1u), "Second item", "2. ");
  // Item 1 text after "1. " is "First item" (10) + "part two" (8) +
  // "part three" (10) = 28 chars. Item 2 text after "2. " is
  // "Second item" (11) chars.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 39, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListWithLinkAndHighlightOnSameRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 1, .count = 1});

  chrome_pdf::AccessibilityHighlightInfo highlight;
  highlight.bounds = gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f);
  highlight.text_range = {.index = 1, .count = 1};
  page_objects_.highlights.push_back(std::move(highlight));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1. First item", "part two", "2. Second item"},
                                {
                                    gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
                                    gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f),
                                    gfx::RectF(50.0f, 48.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());

  const ui::AXNode* item1 = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item1);
  ASSERT_EQ(4u, item1->GetChildCount());
  CheckListMarker(item1->GetChildAtIndex(0u), "1. ");
  EXPECT_EQ("First item", item1->GetChildAtIndex(1u)->GetStringAttribute(
                              ax::mojom::StringAttribute::kName));
  EXPECT_EQ(ax::mojom::Role::kLink, item1->GetChildAtIndex(2u)->GetRole());
  const ui::AXNode* highlight_node = item1->GetChildAtIndex(3u);
  EXPECT_EQ(ax::mojom::Role::kPdfActionableHighlight,
            highlight_node->GetRole());
  EXPECT_EQ("part two", highlight_node->GetStringAttribute(
                            ax::mojom::StringAttribute::kName));

  CheckListItem(list->GetChildAtIndex(1u), "Second item", "2. ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListWithMultiLineHighlight) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityHighlightInfo highlight;
  highlight.note_text = "Highlight note";
  highlight.bounds = gfx::RectF(50.0f, 34.0f, 90.0f, 26.0f);
  highlight.text_range = {.index = 1, .count = 2};
  page_objects_.highlights.push_back(std::move(highlight));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1. First item", "part two ", "part three",
                                 "part four", "2. Second item"},
                                {
                                    gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
                                    gfx::RectF(50.0f, 34.0f, 80.0f, 12.0f),
                                    gfx::RectF(50.0f, 48.0f, 90.0f, 12.0f),
                                    gfx::RectF(50.0f, 62.0f, 80.0f, 12.0f),
                                    gfx::RectF(50.0f, 76.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());

  const ui::AXNode* item1 = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item1);
  ASSERT_EQ(4u, item1->GetChildCount());
  CheckListMarker(item1->GetChildAtIndex(0u), "1. ");
  EXPECT_EQ("First item", item1->GetChildAtIndex(1u)->GetStringAttribute(
                              ax::mojom::StringAttribute::kName));
  const ui::AXNode* highlight_node = item1->GetChildAtIndex(2u);
  EXPECT_EQ(ax::mojom::Role::kPdfActionableHighlight,
            highlight_node->GetRole());
  EXPECT_EQ("part two part three", highlight_node->GetStringAttribute(
                                       ax::mojom::StringAttribute::kName));
  ASSERT_EQ(2u, highlight_node->GetChildCount());
  EXPECT_EQ(2u, highlight_node->GetChildAtIndex(0u)->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kNote,
            highlight_node->GetChildAtIndex(1u)->GetRole());
  EXPECT_EQ("part four", item1->GetChildAtIndex(3u)->GetStringAttribute(
                             ax::mojom::StringAttribute::kName));

  CheckListItem(list->GetChildAtIndex(1u), "Second item", "2. ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicCombinedListMarkerCoveredByLinkAndHighlight) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityLinkInfo link;
  link.url = kChromiumTestUrl;
  link.text_range.index = 0;
  link.text_range.count = 1;
  link.index_in_page = 0;
  link.bounds = gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f);
  page_objects_.links.push_back(std::move(link));

  chrome_pdf::AccessibilityHighlightInfo highlight;
  highlight.text_range.index = 1;
  highlight.text_range.count = 1;
  highlight.bounds = gfx::RectF(50.0f, 40.0f, 110.0f, 12.0f);
  page_objects_.highlights.push_back(std::move(highlight));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"• Linked item", "• Highlighted item"},
                                {
                                    gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
                                    gfx::RectF(50.0f, 40.0f, 110.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());

  const ui::AXNode* item1 = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item1);
  ASSERT_EQ(2u, item1->GetChildCount());
  CheckListMarker(item1->GetChildAtIndex(0u), "• ");
  const ui::AXNode* link_node = item1->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  EXPECT_EQ("Linked item",
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kName));

  const ui::AXNode* item2 = list->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, item2);
  ASSERT_EQ(2u, item2->GetChildCount());
  CheckListMarker(item2->GetChildAtIndex(0u), "• ");
  const ui::AXNode* highlight_node = item2->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kPdfActionableHighlight,
            highlight_node->GetRole());
  EXPECT_EQ("Highlighted item", highlight_node->GetStringAttribute(
                                    ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicStandaloneListMarkerCoveredByLinks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityLinkInfo multi_run_link;
  multi_run_link.url = kChromiumTestUrl;
  multi_run_link.text_range.index = 0;
  multi_run_link.text_range.count = 2;
  multi_run_link.index_in_page = 0;
  multi_run_link.bounds = gfx::RectF(30.0f, 20.0f, 120.0f, 12.0f);
  page_objects_.links.push_back(std::move(multi_run_link));

  chrome_pdf::AccessibilityLinkInfo marker_only_link;
  marker_only_link.url = kChromiumTestUrl;
  marker_only_link.text_range.index = 2;
  marker_only_link.text_range.count = 1;
  marker_only_link.index_in_page = 1;
  marker_only_link.bounds = gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f);
  page_objects_.links.push_back(std::move(marker_only_link));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"•", "Linked item", "•", "Plain item"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
                                    gfx::RectF(30.0f, 40.0f, 10.0f, 12.0f),
                                    gfx::RectF(50.0f, 40.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());

  const ui::AXNode* item1 = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item1);
  ASSERT_EQ(2u, item1->GetChildCount());
  CheckListMarker(item1->GetChildAtIndex(0u), "• ");
  const ui::AXNode* link1 = item1->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kLink, link1->GetRole());
  EXPECT_EQ("Linked item",
            link1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  const ui::AXNode* item2 = list->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, item2);
  ASSERT_EQ(3u, item2->GetChildCount());
  CheckListMarker(item2->GetChildAtIndex(0u), "• ");
  const ui::AXNode* link2 = item2->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kLink, link2->GetRole());
  EXPECT_EQ("", link2->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(0u, link2->GetChildCount());
  const ui::AXNode* text2 = item2->GetChildAtIndex(2u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, text2->GetRole());
  EXPECT_EQ("Plain item",
            text2->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicCombinedListMarkerWithImageAndZeroLengthLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 20.0f, 10.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 0});

  chrome_pdf::AccessibilityImageInfo image = CreateMockInaccessibleImage();
  image.text_run_index = 0;
  image.page_object_index = 0;
  image.bounds = gfx::RectF(40.0f, 20.0f, 8.0f, 8.0f);
  page_objects_.images.push_back(std::move(image));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• Item with image"}, {gfx::RectF(50.0f, 20.0f, 120.0f, 12.0f)});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(1u, list->GetChildCount());

  const ui::AXNode* item = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, item);
  ASSERT_EQ(4u, item->GetChildCount());
  CheckListMarker(item->GetChildAtIndex(0u), "• ");
  EXPECT_EQ(ax::mojom::Role::kLink, item->GetChildAtIndex(1u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kImage, item->GetChildAtIndex(2u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kStaticText, item->GetChildAtIndex(3u)->GetRole());
  EXPECT_EQ("Item with image", item->GetChildAtIndex(3u)->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));
}

// The second link starts inside the first one, so both links hold a copy of
// runs 1 and 2. The first link's last run must not link to the second link's
// copy of an earlier run.
TEST_F(PdfAccessibilityTreeTest, HeuristicPartiallyOverlappingLinks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 100.0f, 98.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 3});
  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/1,
      gfx::RectF(84.0f, 100.0f, 98.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 1, .count = 3});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Alpha", "beta", "gamma", "delta"},
                                {
                                    gfx::RectF(50.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(84.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(118.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(152.0f, 100.0f, 30.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(2u, paragraph->GetChildCount());
  const ui::AXNode* first_link = paragraph->GetChildAtIndex(0u);
  const ui::AXNode* second_link = paragraph->GetChildAtIndex(1u);
  ASSERT_EQ(ax::mojom::Role::kLink, first_link->GetRole());
  ASSERT_EQ(ax::mojom::Role::kLink, second_link->GetRole());
  ASSERT_EQ(1u, first_link->GetChildCount());
  ASSERT_EQ(1u, second_link->GetChildCount());

  const ui::AXNode* first_static_text = first_link->GetChildAtIndex(0u);
  const ui::AXNode* second_static_text = second_link->GetChildAtIndex(0u);
  ASSERT_EQ(3u, first_static_text->GetChildCount());
  ASSERT_EQ(3u, second_static_text->GetChildCount());
  EXPECT_FALSE(first_static_text->GetChildAtIndex(2u)->HasIntAttribute(
      ax::mojom::IntAttribute::kNextOnLineId));
  EXPECT_FALSE(second_static_text->GetChildAtIndex(0u)->HasIntAttribute(
      ax::mojom::IntAttribute::kPreviousOnLineId));
}

// The second link starts on the first link's last run, so both links hold a
// copy of run 1. The two copies must not link to each other.
TEST_F(PdfAccessibilityTreeTest, HeuristicLinkStartingOnPreviousLinksLastRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 100.0f, 64.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 2});
  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/1,
      gfx::RectF(84.0f, 100.0f, 64.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 1, .count = 2});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Alpha", "beta", "gamma"}, {
                                      gfx::RectF(50.0f, 100.0f, 30.0f, 12.0f),
                                      gfx::RectF(84.0f, 100.0f, 30.0f, 12.0f),
                                      gfx::RectF(118.0f, 100.0f, 30.0f, 12.0f),
                                  });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(2u, paragraph->GetChildCount());
  const ui::AXNode* first_link = paragraph->GetChildAtIndex(0u);
  const ui::AXNode* second_link = paragraph->GetChildAtIndex(1u);
  ASSERT_EQ(ax::mojom::Role::kLink, first_link->GetRole());
  ASSERT_EQ(ax::mojom::Role::kLink, second_link->GetRole());
  ASSERT_EQ(1u, first_link->GetChildCount());
  ASSERT_EQ(1u, second_link->GetChildCount());

  const ui::AXNode* first_static_text = first_link->GetChildAtIndex(0u);
  const ui::AXNode* second_static_text = second_link->GetChildAtIndex(0u);
  ASSERT_EQ(2u, first_static_text->GetChildCount());
  ASSERT_EQ(2u, second_static_text->GetChildCount());
  EXPECT_FALSE(first_static_text->GetChildAtIndex(1u)->HasIntAttribute(
      ax::mojom::IntAttribute::kNextOnLineId));
  EXPECT_FALSE(second_static_text->GetChildAtIndex(0u)->HasIntAttribute(
      ax::mojom::IntAttribute::kPreviousOnLineId));
}

// The highlight ends before the link's last run, so adding it must not step
// back and add the link's last run again as plain text.
TEST_F(PdfAccessibilityTreeTest, HeuristicHighlightInsideMultiRunLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 100.0f, 98.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 3});
  chrome_pdf::AccessibilityHighlightInfo highlight;
  highlight.bounds = gfx::RectF(50.0f, 100.0f, 30.0f, 12.0f);
  highlight.text_range = {.index = 0, .count = 1};
  page_objects_.highlights.push_back(std::move(highlight));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Alpha", "beta", "gamma", "delta"},
                                {
                                    gfx::RectF(50.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(84.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(118.0f, 100.0f, 30.0f, 12.0f),
                                    gfx::RectF(152.0f, 100.0f, 30.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(3u, paragraph->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kLink, paragraph->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kPdfActionableHighlight,
            paragraph->GetChildAtIndex(1u)->GetRole());
  const ui::AXNode* static_text = paragraph->GetChildAtIndex(2u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ("delta",
            static_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

// The second link only covers the first link's last run. Its copy of that run
// must not join the line, so the first link's copy still links to the next run.
TEST_F(PdfAccessibilityTreeTest, HeuristicLinkNestedInPreviousLinksLastRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/0,
      gfx::RectF(50.0f, 100.0f, 64.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 0, .count = 2});
  page_objects_.links.emplace_back(
      kChromiumTestUrl, /*index_in_page=*/1,
      gfx::RectF(84.0f, 100.0f, 30.0f, 12.0f),
      chrome_pdf::AccessibilityTextRunRangeInfo{.index = 1, .count = 1});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Alpha", "beta", "gamma"}, {
                                      gfx::RectF(50.0f, 100.0f, 30.0f, 12.0f),
                                      gfx::RectF(84.0f, 100.0f, 30.0f, 12.0f),
                                      gfx::RectF(118.0f, 100.0f, 30.0f, 12.0f),
                                  });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(3u, paragraph->GetChildCount());
  const ui::AXNode* first_link = paragraph->GetChildAtIndex(0u);
  const ui::AXNode* second_link = paragraph->GetChildAtIndex(1u);
  const ui::AXNode* static_text = paragraph->GetChildAtIndex(2u);
  ASSERT_EQ(ax::mojom::Role::kLink, first_link->GetRole());
  ASSERT_EQ(ax::mojom::Role::kLink, second_link->GetRole());
  ASSERT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  ASSERT_EQ(1u, first_link->GetChildCount());
  ASSERT_EQ(1u, second_link->GetChildCount());
  ASSERT_EQ(1u, static_text->GetChildCount());

  const ui::AXNode* first_static_text = first_link->GetChildAtIndex(0u);
  const ui::AXNode* second_static_text = second_link->GetChildAtIndex(0u);
  ASSERT_EQ(2u, first_static_text->GetChildCount());
  ASSERT_EQ(1u, second_static_text->GetChildCount());
  EXPECT_EQ(static_text->GetChildAtIndex(0u)->id(),
            first_static_text->GetChildAtIndex(1u)->GetIntAttribute(
                ax::mojom::IntAttribute::kNextOnLineId));
  const ui::AXNode* nested_inline_text_box =
      second_static_text->GetChildAtIndex(0u);
  EXPECT_FALSE(nested_inline_text_box->HasIntAttribute(
      ax::mojom::IntAttribute::kPreviousOnLineId));
  EXPECT_FALSE(nested_inline_text_box->HasIntAttribute(
      ax::mojom::IntAttribute::kNextOnLineId));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListRequiresSequence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "1." and "2." form a confirmed list. "4." fails the sequence check
  // (expects 3) so it cannot continue the list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item A", "2.", "Item B", "4.", "Item C"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item A", "Item B"},
                   {"1. ", "2. "});
  CheckParagraph(page->GetChildAtIndex(1u), "4.Item C");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListUnconfirmedSingleItem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A lone "1." followed by normal paragraphs is unconfirmed (no "2."
  // follows) and stays a paragraph, not an ol.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.", "Something", "Normal paragraph line 1.",
                                 "Normal paragraph line 2."},
                                {
                                    gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 20.0f, 65.0f, 12.0f),
                                    gfx::RectF(30.0f, 50.0f, 120.0f, 12.0f),
                                    gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1.Something");
  CheckParagraph(page->GetChildAtIndex(1u), "Normal paragraph line 1.");
  CheckParagraph(page->GetChildAtIndex(2u), "Normal paragraph line 2.");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListLookaheadLimit) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "1." followed by 16 lines of text exceeds the 15-line lookahead limit
  // before reaching "2. Item", so "1." is not confirmed as an ordered list.
  std::vector<std::string> texts = {"1.", "Line 0"};
  std::vector<gfx::RectF> bounds = {gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 20.0f, 80.0f, 12.0f)};
  for (int i = 1; i <= 16; ++i) {
    texts.push_back("Line");
    bounds.emplace_back(30.0f, 20.0f + i * 15.0f, 100.0f, 12.0f);
  }
  texts.push_back("2. Item");
  bounds.emplace_back(30.0f, 20.0f + 17 * 15.0f, 60.0f, 12.0f);

  const ui::AXNode* page = SetUpUniformHeuristicPage(texts, bounds);
  ASSERT_NE(nullptr, page);
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kList, page->GetChildAtIndex(i)->GetRole());
  }

  // Reaching the limit records the overflow bucket.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 50, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListLookaheadLimitAfterParagraph) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Same as above, but "1." follows a paragraph with normal line spacing, so
  // it merges into that paragraph instead of starting a new block.
  std::vector<std::string> texts = {"Intro paragraph", "1.", "Line 0"};
  std::vector<gfx::RectF> bounds = {gfx::RectF(30.0f, 20.0f, 100.0f, 12.0f),
                                    gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 35.0f, 80.0f, 12.0f)};
  for (int i = 2; i <= 17; ++i) {
    texts.push_back("Line");
    bounds.emplace_back(30.0f, 20.0f + i * 15.0f, 100.0f, 12.0f);
  }
  texts.push_back("2. Item");
  bounds.emplace_back(30.0f, 20.0f + 18 * 15.0f, 60.0f, 12.0f);

  const ui::AXNode* page = SetUpUniformHeuristicPage(texts, bounds);
  ASSERT_NE(nullptr, page);
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kList, page->GetChildAtIndex(i)->GetRole());
  }

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 50, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListNarrowRaggedRightColumn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Demonstrates the right-edge check's known weak spot in a narrow
  // ragged-right column.
  // Item 3 has a wrapped line ending at 115px, 35px short of the next line's
  // right edge (150px), exceeding the 1.5em = 24px tolerance for 12pt text.
  // So the next line at the margin (x=30px) becomes a separate paragraph, not a
  // continuation.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Item one start", "Item one continuation at margin",
       "2. Item two start", "Item two continuation at margin",
       "3. Item three start", "Ragged line ending short",
       "Continuation breaks into paragraph"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),  // right = 150.0f
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),  // right = 150.0f
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),  // right = 150.0f
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),  // right = 150.0f
          gfx::RectF(50.0f, 80.0f, 100.0f, 12.0f),  // right = 150.0f
          gfx::RectF(30.0f, 95.0f, 85.0f,
                     12.0f),  // right = 115.0f (35px short > 24px)
          gfx::RectF(30.0f, 110.0f, 120.0f, 12.0f),  // right = 150.0f
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item one startItem one continuation at margin",
                    "Item two startItem two continuation at margin",
                    "Item three startRagged line ending short"},
                   {"1. ", "2. ", "3. "});
  CheckParagraph(page->GetChildAtIndex(1u),
                 "Continuation breaks into paragraph");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListGapAfterFirstLineNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "1." with a paragraph gap right after its line is a numbered heading
  // followed by body text, so the later "2." does not confirm an ol.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.", "Introduction", "Body line one.",
                                 "Body line two.", "2.", "Methods"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 20.0f, 80.0f, 12.0f),
                                    gfx::RectF(30.0f, 50.0f, 150.0f, 12.0f),
                                    gfx::RectF(30.0f, 63.0f, 150.0f, 12.0f),
                                    gfx::RectF(30.0f, 76.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 76.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1.Introduction");
  CheckParagraph(page->GetChildAtIndex(1u),
                 "Body line one.Body line two.2.Methods");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListGapBeforeSublistIsList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 1. Notify the board of:
  //
  //    • First reason
  //    • Second reason
  // 2. Next item
  //
  // The paragraph gap after "1." is followed by an indented sublist, so the
  // later "2." still confirms an ol.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Notify the board of:", "•", "First reason", "•", "Second reason",
       "2.", "Next item"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 54.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 50.0f, 80.0f, 12.0f),
          gfx::RectF(50.0f, 67.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 63.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 76.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 76.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ("ol",
            list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, list->GetChildCount());
  const ui::AXNode* sublist = CheckListItemWithNestedList(
      list->GetChildAtIndex(0u), "Notify the board of:", "1. ", "ul");
  CheckUnorderedList(sublist, {"First reason", "Second reason"});
  CheckListItem(list->GetChildAtIndex(1u), "Next item", "2. ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListGapBeforeSingleItemSublistIsList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 1. Notify the board of:
  //
  //    • Only reason
  // 2. Next item
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Notify the board of:", "•", "Only reason", "2.", "Next item"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 54.0f, 4.0f, 4.0f),
          gfx::RectF(65.0f, 50.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 63.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 63.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ("ol",
            list->GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, list->GetChildCount());
  const ui::AXNode* sublist = CheckListItemWithNestedList(
      list->GetChildAtIndex(0u), "Notify the board of:", "1. ", "ul");
  CheckUnorderedList(sublist, {"Only reason"});
  CheckListItem(list->GetChildAtIndex(1u), "Next item", "2. ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListGapBeforeFarMarkerNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The bullet after the gap is indented past the nesting limit, so it is not
  // a sublist and "1." stays a numbered heading.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Introduction", "•", "Far reason", "2.", "Methods"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 80.0f, 12.0f),
          gfx::RectF(200.0f, 54.0f, 4.0f, 4.0f),
          gfx::RectF(215.0f, 50.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 63.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 63.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1.Introduction");
  CheckUnorderedList(page->GetChildAtIndex(1u), {"Far reason"});
  CheckParagraph(page->GetChildAtIndex(2u), "2.Methods");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListGapBeforeIndentedTextNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The line after the gap is indented but has no list marker, so it is a
  // first-line-indented paragraph under a numbered heading, not a sublist.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.", "Introduction", "Indented body line.",
                                 "Body line two.", "2.", "Methods"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 20.0f, 80.0f, 12.0f),
                                    gfx::RectF(50.0f, 50.0f, 130.0f, 12.0f),
                                    gfx::RectF(30.0f, 63.0f, 150.0f, 12.0f),
                                    gfx::RectF(30.0f, 76.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 76.0f, 80.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1.Introduction");
  CheckParagraph(page->GetChildAtIndex(1u),
                 "Indented body line.Body line two.2.Methods");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListStartsAboveOne) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A list resuming at "5." (e.g. at the top of a new page) forms an ol once
  // "6." confirms it.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"5.", "Item E", "6.", "Item F", "7.", "Item G"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 35.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 50.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item E", "Item F", "Item G"},
                   {"5. ", "6. ", "7. "});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListStartReason",
      ListStartReason::kDecimalStartsAboveOne, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListSpacedItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Items separated by paragraph-sized gaps stay in one ol list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1.", "Item A", "2.", "Item B", "3.", "Item C"},
      {
          gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 50.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 80.0f, 10.0f, 12.0f),
          gfx::RectF(45.0f, 80.0f, 60.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Item A", "Item B", "Item C"},
                   {"1. ", "2. ", "3. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNumberedHeadingsWithBodyNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A body-size, non-bold "1. Minimum...", a body paragraph, then
  // "2. IsoFLOP..." -> not an ol (pdf_06 case).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Minimum something",
       "Body paragraph text following the section heading.",
       "2. IsoFLOP something"},
      {
          gfx::RectF(30.0f, 20.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 50.0f, 150.0f, 12.0f),
          gfx::RectF(30.0f, 80.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  // None of the children should be an ol list.
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kList, page->GetChildAtIndex(i)->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBoldOrderedListItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Bold "1. Apple", "2. Banana", "3. Cherry" on consecutive lines -> an ol
  // with 3 items (the pdf_29 case).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Apple", "2. Banana", "3. Cherry"},
      {
          gfx::RectF(30.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 60.0f, 12.0f),
      },
      {}, {CreateBoldStyle(), CreateBoldStyle(), CreateBoldStyle()});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Apple", "Banana", "Cherry"},
                   {"1. ", "2. ", "3. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicBoldOrderedListFollowedByBodyText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The bold "2. Orange" is heading-styled because normal text follows, but it
  // continues the list rather than becoming a heading.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Apple", "2. Orange", "Kale"},
      {
          gfx::RectF(30.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 63.0f, 60.0f, 12.0f),
      },
      {}, {CreateBoldStyle(), CreateBoldStyle(), CreateNormalStyle()});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Apple", "Orange"},
                   {"1. ", "2. "});
  CheckParagraph(page->GetChildAtIndex(1u), "Kale");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicHeadingEndsOrderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The bold "Summary" has tight line spacing with item 2 and is aligned with
  // the markers. Rather than being absorbed into item 2 as wrapped text, it
  // ends the list and becomes a heading.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Apple", "2. Banana", "Summary", "Body text."},
      {
          gfx::RectF(30.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 59.0f, 100.0f, 12.0f),
      },
      {},
      {CreateNormalStyle(), CreateNormalStyle(), CreateBoldStyle(),
       CreateNormalStyle()});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"Apple", "Banana"},
                   {"1. ", "2. "});

  const ui::AXNode* heading = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("Summary", heading->GetChildAtIndex(0u)->GetStringAttribute(
                           ax::mojom::StringAttribute::kName));

  CheckParagraph(page->GetChildAtIndex(2u), "Body text.");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListOutOfSequenceEndsItem) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "1." and "2." form a confirmed list. "4." has tight line spacing with
  // item 2. Rather than being absorbed into item 2 as wrapped text, the
  // out-of-sequence marker ends the item and becomes a paragraph.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.", "A", "2.", "B", "4.", "C"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 20.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 33.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 33.0f, 60.0f, 12.0f),
                                    gfx::RectF(30.0f, 46.0f, 10.0f, 12.0f),
                                    gfx::RectF(45.0f, 46.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"A", "B"}, {"1. ", "2. "});
  CheckParagraph(page->GetChildAtIndex(1u), "4.C");
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TopLevelOrderedListItemCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kOutOfSequenceMarker, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListFirstLineIndent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Ordered list where the number is indented and wrapped lines return to the
  // margin (e.g. marker at x=50, margin at x=30).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Item one start", "Item one continuation at margin",
       "2. Item two start", "Item two continuation at margin",
       "3. Item three start", "Item three continuation at margin"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 80.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 95.0f, 120.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item one startItem one continuation at margin",
                    "Item two startItem two continuation at margin",
                    "Item three startItem three continuation at margin"},
                   {"1. ", "2. ", "3. "});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListFirstLineIndentEndsAtGap) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // The same list as above followed by a paragraph-sized gap and a body
  // paragraph at the margin. The paragraph is not absorbed into item 3.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Item one start", "Item one continuation at margin",
       "2. Item two start", "Item two continuation at margin",
       "3. Item three start", "Item three continuation at margin",
       "Body paragraph at margin"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 80.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 95.0f, 120.0f, 12.0f),
          gfx::RectF(30.0f, 130.0f, 120.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item one startItem one continuation at margin",
                    "Item two startItem two continuation at margin",
                    "Item three startItem three continuation at margin"},
                   {"1. ", "2. ", "3. "});
  CheckParagraph(page->GetChildAtIndex(1u), "Body paragraph at margin");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicUnorderedListOutdentUnchanged) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A bulleted list with an outdented wrapped line at the margin is not
  // treated as a first-line indent list; the outdent terminates the list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• First bullet", "Line at margin", "• Second bullet"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"First bullet"}, "• ");
  CheckParagraph(page->GetChildAtIndex(1u), "Line at margin");
  CheckUnorderedList(page->GetChildAtIndex(2u), {"Second bullet"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListShortLastLineEndsBeforeParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Item 3 has a short line ending at 110px.
  // The following body paragraph starts at the margin (x=30px, 2.25em outdent)
  // with normal line spacing, but is NOT absorbed into item 3 because item 3's
  // line ended more than 1.5em short of the paragraph's right edge (150px).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First item start", "First item continuation at margin",
       "2. Second item start", "Second item continuation at margin",
       "3. To solicit feedback", "Data collection took place at margin"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),  // right = 150.0f
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),  // right = 150.0f
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),  // right = 150.0f
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),  // right = 150.0f
          gfx::RectF(50.0f, 80.0f, 60.0f,
                     12.0f),  // right = 110.0f (short line)
          gfx::RectF(30.0f, 95.0f, 120.0f,
                     12.0f),  // right = 150.0f (normal spacing)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"First item startFirst item continuation at margin",
                    "Second item startSecond item continuation at margin",
                    "To solicit feedback"},
                   {"1. ", "2. ", "3. "});
  CheckParagraph(page->GetChildAtIndex(1u),
                 "Data collection took place at margin");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicOrderedListOutdentBeyondLimitEnds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Markers at x=70px. Items 1 and 2 wrap to x=30px (36px < 40px < 3.0em *
  // 16px = 48px for 12pt text), so they continue. Item 3 wraps to x=20px (50px
  // > 48px), which exceeds kMaxFirstLineIndentEm and ends the item even though
  // the line above is full.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Item one start", "Item one continuation", "2. Item two start",
       "Item two continuation", "3. Item three start",
       "Line outdented beyond limit"},
      {
          gfx::RectF(70.0f, 20.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 35.0f, 120.0f, 12.0f),
          gfx::RectF(70.0f, 50.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
          gfx::RectF(70.0f, 80.0f, 80.0f, 12.0f),
          gfx::RectF(20.0f, 95.0f, 130.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u),
                   {"Item one startItem one continuation",
                    "Item two startItem two continuation", "Item three start"},
                   {"1. ", "2. ", "3. "});
  CheckParagraph(page->GetChildAtIndex(1u), "Line outdented beyond limit");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicOrderedListWrapStartingWithSmallRaisedRunContinues) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Item 1's 12pt text ends 20px short of the right edge (within 1.5em = 24px)
  // and wraps back 40px from the marker (within 3.0em = 48px) onto a line
  // starting with a 6pt raised run. Limits use the item's 12pt font size, not
  // the 6pt run's, so the wrapped line stays in item 1.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 6.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(7,
                                                          CreateNormalStyle()),
      MakeCharVector({"1. Item one start", "1", "Item one continuation",
                      "2. Item two start", "Item two continuation",
                      "3. Item three start", "Item three continuation"}),
      {
          gfx::RectF(70.0f, 20.0f, 60.0f, 12.0f),
          gfx::RectF(30.0f, 32.0f, 6.0f, 6.0f),
          gfx::RectF(36.0f, 35.0f, 114.0f, 12.0f),
          gfx::RectF(70.0f, 50.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 65.0f, 120.0f, 12.0f),
          gfx::RectF(70.0f, 80.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 95.0f, 120.0f, 12.0f),
      });
  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(3u, list->GetChildCount());

  const ui::AXNode* first_item = list->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_item);
  EXPECT_EQ(ax::mojom::Role::kListItem, first_item->GetRole());
  ASSERT_EQ(4u, first_item->GetChildCount());
  CheckListMarker(first_item->GetChildAtIndex(0u), "1. ");
  EXPECT_EQ("Item one start",
            first_item->GetChildAtIndex(1u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));
  EXPECT_EQ("1", first_item->GetChildAtIndex(2u)->GetStringAttribute(
                     ax::mojom::StringAttribute::kName));
  EXPECT_EQ("Item one continuation",
            first_item->GetChildAtIndex(3u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));

  CheckListItem(list->GetChildAtIndex(1u),
                "Item two startItem two continuation", "2. ");
  CheckListItem(list->GetChildAtIndex(2u),
                "Item three startItem three continuation", "3. ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListIndentedParagraphEndsItem) {
  // Markers and wrapped lines share the margin (x=30px), and item text starts
  // at x=60px after "1. ". The paragraph after the list has no extra spacing
  // but is indented to x=70px after a short line, so it ends the last item.
  ExpectOrderedListEndsBeforeIndentedParagraph(/*item_two_end_width=*/60.0f);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicListLineShortByUnderTwoEmEndsItemBeforeIndent) {
  // Item 2's last line ends 28px short of the right edge (180px), as justified
  // text often does. That's more than the 1.5em = 24px tolerance for 12pt
  // text, so the indented line after it starts a paragraph.
  ExpectOrderedListEndsBeforeIndentedParagraph(/*item_two_end_width=*/122.0f);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicListShortLineWrapAtItemTextContinues) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A hanging-indent line at the item text column (x=45px) continues the item
  // even after a short line.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Short first line", "Wrapped at item text", "•", "Second item"},
      {
          gfx::RectF(30.0f, 44.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 40.0f, 60.0f, 12.0f),
          gfx::RectF(45.0f, 53.0f, 135.0f, 12.0f),
          gfx::RectF(30.0f, 70.0f, 4.0f, 4.0f),
          gfx::RectF(45.0f, 66.0f, 135.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"Short first lineWrapped at item text", "Second item"},
                     "• ");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicListIndentedLineAfterFullLineContinues) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A line indented past the item text (x=50px) continues the item when the
  // line above reached the right edge.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• Full width line", "Indented continuation", "• Second"},
      {
          gfx::RectF(30.0f, 40.0f, 150.0f, 12.0f),
          gfx::RectF(70.0f, 53.0f, 110.0f, 12.0f),
          gfx::RectF(30.0f, 66.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u),
                     {"Full width lineIndented continuation", "Second"}, "• ");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicListWrappedLineStartingWithLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A wrapped line that starts with a citation link stays in the item. The
  // short ", " after the link must not be mistaken for a line ending before an
  // indented paragraph.
  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(50.0f, 33.0f, 40.0f, 12.0f);
  link.url = kChromiumTestUrl;
  link.text_range.index = 1;
  link.text_range.count = 1;
  page_objects_.links.push_back(link);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• First item text", "Link", ", ", "more text", "• Second"},
      {
          gfx::RectF(30.0f, 20.0f, 150.0f, 12.0f),
          gfx::RectF(50.0f, 33.0f, 40.0f, 12.0f),
          gfx::RectF(90.0f, 33.0f, 20.0f, 12.0f),
          gfx::RectF(110.0f, 33.0f, 70.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 80.0f, 12.0f),
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  const ui::AXNode* list = page->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());
  // Marker, item text, link, and the text after the link.
  EXPECT_EQ(4u, list->GetChildAtIndex(0u)->GetChildCount());
  CheckListItem(list->GetChildAtIndex(1u), "Second");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNumberedHeadingNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // A bold "1. Introduction" followed by normal body text is a heading,
  // not an ol.
  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1. Introduction", "Body text."},
                                {gfx::RectF(30.0f, 40.0f, 80.0f, 12.0f),
                                 gfx::RectF(30.0f, 60.0f, 100.0f, 12.0f)},
                                {}, {CreateBoldStyle(), CreateNormalStyle()});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("1. Introduction", heading->GetChildAtIndex(0u)->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));

  CheckParagraph(page->GetChildAtIndex(1u), "Body text.");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicNumberedHeadingsWithBodyBetween) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Bold "1. Introduction" and "2. Methods", each followed by tightly spaced
  // body text, are not confirmed as an ol. The first is a heading.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. Introduction", "Body text one.", "2. Methods", "Body text two."},
      {
          gfx::RectF(30.0f, 20.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 33.0f, 100.0f, 12.0f),
          gfx::RectF(30.0f, 46.0f, 80.0f, 12.0f),
          gfx::RectF(30.0f, 59.0f, 100.0f, 12.0f),
      },
      {},
      {CreateBoldStyle(), CreateNormalStyle(), CreateBoldStyle(),
       CreateNormalStyle()});
  ASSERT_NE(nullptr, page);
  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("1. Introduction", heading->GetChildAtIndex(0u)->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));
  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kList, page->GetChildAtIndex(i)->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest, HeuristicDecimalsAndYearsNotList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"1.5 mm thickness", "2023. The experiment",
                                 "2.4 Modelli di machine learning"},
                                {gfx::RectF(30.0f, 40.0f, 120.0f, 12.0f),
                                 gfx::RectF(30.0f, 60.0f, 120.0f, 12.0f),
                                 gfx::RectF(30.0f, 80.0f, 160.0f, 12.0f)});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1.5 mm thickness");
  CheckParagraph(page->GetChildAtIndex(1u), "2023. The experiment");
  CheckParagraph(page->GetChildAtIndex(2u), "2.4 Modelli di machine learning");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicSortBlockNodesByVerticalBands) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // 10 text runs emitted in out-of-order authoring sequence:
  // 0. Running header (y = 56)
  // 1. Running footer (y = 920)
  // 2. Left column line 1 (y = 470)
  // 3. Left column line 2 (y = 485)
  // 4. Right column line 1 (y = 470)
  // 5. Right column line 2 (y = 485)
  // 6. Title (y = 120, font size 18)
  // 7. Author footnote (y = 750)
  // 8. Abstract (y = 250)
  // 9. DOI header (y = 58)
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.0f, 9.0f, 10.0f, 10.0f, 10.0f, 10.0f, 18.0f, 9.0f,
                      10.0f, 9.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, heading_style, normal_style, normal_style, normal_style},
      MakeCharVector({"JournalHeader", "JournalFooter", "LeftColLine1",
                      "LeftColLine2", "RightColLine1", "RightColLine2",
                      "PaperTitle", "AuthorFootnote", "PaperAbstract",
                      "DOIHeader"}),
      {gfx::RectF(50.0f, 56.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 920.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 470.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 485.0f, 200.0f, 14.0f),
       gfx::RectF(300.0f, 470.0f, 200.0f, 14.0f),
       gfx::RectF(300.0f, 485.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 120.0f, 500.0f, 20.0f),
       gfx::RectF(50.0f, 750.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 250.0f, 500.0f, 14.0f),
       gfx::RectF(400.0f, 58.0f, 150.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(8u, page->GetChildCount());

  // Expected visual reading order after sorting vertical bands top-to-bottom
  // while preserving stream order within each band. A block below a gap starts
  // a new band only if it was emitted before a band block above it in its
  // column:
  // 0. JournalHeader (Band 0 at y = 56)
  // 1. DOIHeader (Band 0 at y = 58, overlapping y = 56..70)
  // 2. PaperTitle (Band 1 at y = 120; emitted before DOIHeader above it)
  // 3. PaperAbstract (Band 1 at y = 250; emitted after PaperTitle)
  // 4. LeftColumn (Band 2 at y = 470; emitted before both Band 1 blocks)
  // 5. RightColumn (Band 2 at y = 470, overlapping LeftColumn)
  // 6. AuthorFootnote (Band 2 at y = 750; emitted after LeftColumn)
  // 7. JournalFooter (Band 3 at y = 920; emitted before LeftColumn)
  constexpr std::array<std::string_view, 8> kExpectedTexts = {
      "JournalHeader",
      "DOIHeader",
      "PaperTitle",
      "PaperAbstract",
      "LeftColLine1LeftColLine2",
      "RightColLine1RightColLine2",
      "AuthorFootnote",
      "JournalFooter"};

  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// Paragraph breaks in side-by-side columns can line up into page-wide vertical
// gaps. Those gaps must not split the columns into separate bands, or headings
// from both columns would interleave by `y`. A title emitted last still splits
// off, since the blocks below it were emitted before it.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsStaggeredColumnsInStreamOrder) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // The footer is emitted first, followed by the left column, the right
  // column, and the title. Each column heading sits in a gap of the other
  // column.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.0f, 10.0f, 14.0f, 10.0f, 10.0f, 14.0f, 10.0f, 18.0f},
      {normal_style, normal_style, heading_style, normal_style, normal_style,
       heading_style, normal_style, heading_style},
      MakeCharVector({"PageFooter", "LeftIntro", "LeftHeading", "LeftBody",
                      "RightIntro", "RightHeading", "RightBody", "PageTitle"}),
      {gfx::RectF(50.0f, 950.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 300.0f, 150.0f, 18.0f),
       gfx::RectF(50.0f, 330.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 250.0f, 150.0f, 18.0f),
       gfx::RectF(450.0f, 280.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 120.0f, 300.0f, 20.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(8u, page->GetChildCount());

  // The title moves to the start and the footer to the end, while the columns
  // keep stream order.
  constexpr std::array<std::string_view, 8> kExpectedTexts = {
      "PageTitle",  "LeftIntro",    "LeftHeading", "LeftBody",
      "RightIntro", "RightHeading", "RightBody",   "PageFooter"};

  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// Side-by-side columns emitted right column first keep stream order, even when
// their vertical gaps line up.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsRightColumnFirstStreamOrder) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"RightTop", "RightBottom", "LeftTop", "LeftBottom"}),
      {gfx::RectF(450.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 300.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 250.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 350.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  constexpr std::array<std::string_view, 4> kExpectedTexts = {
      "RightTop", "RightBottom", "LeftTop", "LeftBottom"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// A full-width block below side-by-side columns but emitted before them moves
// after both columns.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesMovesFullWidthBlockBelowColumns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // Two lines per column, so the move up to the right column breaks the
  // paragraph instead of joining both columns' first lines.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"FullWidth", "LeftColLine1", "LeftColLine2",
                      "RightColLine1", "RightColLine2"}),
      {gfx::RectF(50.0f, 300.0f, 700.0f, 14.0f),
       gfx::RectF(50.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 215.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 215.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  constexpr std::array<std::string_view, 3> kExpectedTexts = {
      "LeftColLine1LeftColLine2", "RightColLine1RightColLine2", "FullWidth"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// Blocks that overlap vertically keep stream order, even when the block emitted
// later starts higher (e.g. a label on the first line of a list item).
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsVerticallyOverlappingBlocksInStreamOrder) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // `Later` starts 5px above `Earlier` and overlaps it in both directions.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style},
      MakeCharVector({"EarlierLine1", "EarlierLine2", "Later"}),
      {gfx::RectF(50.0f, 210.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 225.0f, 300.0f, 14.0f),
       gfx::RectF(200.0f, 205.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  constexpr std::array<std::string_view, 2> kExpectedTexts = {
      "EarlierLine1EarlierLine2", "Later"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// A sidebar callout at the top of the right column emitted after continuous
// body text that wraps from the left column to the bottom of the right column
// keeps its stream order instead of interrupting the body text.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsSidebarCalloutAfterBridgedColumns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // `LeftBody` spans y = 110..200, bridging the vertical gap in the right
  // column between `SidebarCallout` (y = 110..139) and `RightBodyContinuation`
  // (y = 160..189).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/std::vector<float>(9, 10.0f),
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(9, normal_style),
      MakeCharVector({"LeftBodyLine1", "LeftBodyLine2", "LeftBodyLine3",
                      "LeftBodyLine4", "LeftBodyLine5", "RightBodyLine1",
                      "RightBodyLine2", "SidebarCalloutLine1",
                      "SidebarCalloutLine2"}),
      {gfx::RectF(50.0f, 110.0f, 300.0f, 18.0f),
       gfx::RectF(50.0f, 128.0f, 300.0f, 18.0f),
       gfx::RectF(50.0f, 146.0f, 300.0f, 18.0f),
       gfx::RectF(50.0f, 164.0f, 300.0f, 18.0f),
       gfx::RectF(50.0f, 182.0f, 300.0f, 18.0f),
       gfx::RectF(450.0f, 160.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 175.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 125.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  constexpr std::array<std::string_view, 3> kExpectedTexts = {
      "LeftBodyLine1LeftBodyLine2LeftBodyLine3LeftBodyLine4LeftBodyLine5",
      "RightBodyLine1RightBodyLine2", "SidebarCalloutLine1SidebarCalloutLine2"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    CheckParagraph(page->GetChildAtIndex(i), kExpectedTexts[i]);
  }
}

// A narrow section heading below two side-by-side columns stays with the wider
// paragraph beneath it, even when the right column is emitted later and only
// overlaps the wider paragraph horizontally.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesCutsAboveNarrowSectionHeading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // `SectionHeading` (x = 50..320) stops short of `RightCol` (x = 450..750),
  // while `SectionIntro` (x = 50..550) spans into `RightCol`. Both top columns
  // should precede `SectionHeading`.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 16.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, heading_style, normal_style, normal_style,
       normal_style},
      MakeCharVector({"LeftColLine1", "LeftColLine2", "SectionHeading",
                      "SectionIntro", "RightColLine1", "RightColLine2"}),
      {gfx::RectF(50.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 125.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 220.0f, 270.0f, 18.0f),
       gfx::RectF(50.0f, 255.0f, 500.0f, 14.0f),
       gfx::RectF(450.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 125.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "LeftColLine1LeftColLine2");
  CheckParagraph(page->GetChildAtIndex(1u), "RightColLine1RightColLine2");

  const ui::AXNode* heading = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("SectionHeading", heading->GetChildAtIndex(0u)->GetStringAttribute(
                                  ax::mojom::StringAttribute::kName));

  CheckParagraph(page->GetChildAtIndex(3u), "SectionIntro");
}

// Same as above, but the right column is shorter than the left column.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesCutsAboveNarrowSectionHeadingUnevenColumns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // `LeftCol` spans y = 110..154, while `RightCol` spans y = 110..139.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 16.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, heading_style, normal_style,
       normal_style, normal_style},
      MakeCharVector({"LeftColLine1", "LeftColLine2", "LeftColLine3",
                      "SectionHeading", "SectionIntro", "RightColLine1",
                      "RightColLine2"}),
      {gfx::RectF(50.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 125.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 140.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 220.0f, 270.0f, 18.0f),
       gfx::RectF(50.0f, 255.0f, 500.0f, 14.0f),
       gfx::RectF(450.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 125.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u),
                 "LeftColLine1LeftColLine2LeftColLine3");
  CheckParagraph(page->GetChildAtIndex(1u), "RightColLine1RightColLine2");

  const ui::AXNode* heading = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("SectionHeading", heading->GetChildAtIndex(0u)->GetStringAttribute(
                                  ax::mojom::StringAttribute::kName));

  CheckParagraph(page->GetChildAtIndex(3u), "SectionIntro");
}

// Same as above, but with three columns, where only the last one is emitted
// after the wide paragraph.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesCutsAboveNarrowSectionHeadingThreeColumns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 1200, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{10.0f, 10.0f, 10.0f, 10.0f, 16.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style, heading_style,
       normal_style, normal_style, normal_style},
      MakeCharVector({"LeftColLine1", "LeftColLine2", "MidColLine1",
                      "MidColLine2", "SectionHeading", "SectionIntro",
                      "RightColLine1", "RightColLine2"}),
      {gfx::RectF(50.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 125.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 125.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 220.0f, 270.0f, 18.0f),
       gfx::RectF(50.0f, 255.0f, 1100.0f, 14.0f),
       gfx::RectF(850.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(850.0f, 125.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(5u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "LeftColLine1LeftColLine2");
  CheckParagraph(page->GetChildAtIndex(1u), "MidColLine1MidColLine2");
  CheckParagraph(page->GetChildAtIndex(2u), "RightColLine1RightColLine2");

  const ui::AXNode* heading = page->GetChildAtIndex(3u);
  ASSERT_NE(nullptr, heading);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  ASSERT_EQ(1u, heading->GetChildCount());
  EXPECT_EQ("SectionHeading", heading->GetChildAtIndex(0u)->GetStringAttribute(
                                  ax::mojom::StringAttribute::kName));

  CheckParagraph(page->GetChildAtIndex(4u), "SectionIntro");
}

// In two columns, a lower right paragraph emitted before the upper right one
// cuts the band right above itself. The lower left paragraph stays in the band
// above, since cutting above it would interleave the two columns.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsColumnsWhenCuttingBelowOtherColumn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // `LeftPara2` (y = 170..199) is in the gap between `RightPara1`
  // (y = 110..139) and `RightPara2` (y = 230..259).
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/std::vector<float>(8, 10.0f),
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(8, normal_style),
      MakeCharVector({"LeftPara1Line1", "LeftPara1Line2", "LeftPara2Line1",
                      "LeftPara2Line2", "RightPara2Line1", "RightPara2Line2",
                      "RightPara1Line1", "RightPara1Line2"}),
      {gfx::RectF(50.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 125.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 170.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 185.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 230.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 245.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 110.0f, 300.0f, 14.0f),
       gfx::RectF(450.0f, 125.0f, 300.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  constexpr std::array<std::string_view, 4> kExpectedTexts = {
      "LeftPara1Line1LeftPara1Line2", "LeftPara2Line1LeftPara2Line2",
      "RightPara1Line1RightPara1Line2", "RightPara2Line1RightPara2Line2"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    CheckParagraph(page->GetChildAtIndex(i), kExpectedTexts[i]);
  }
}

// A right-aligned footer emitted first must stay after a short left-aligned
// closing paragraph that does not overlap the footer horizontally.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesKeepsShortParagraphBeforeEarlyFooter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.0f, 10.0f, 10.0f, 10.0f},
      {normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"42", "BodyLine1", "BodyLine2", "ShortClosing"}),
      {gfx::RectF(700.0f, 950.0f, 30.0f, 12.0f),
       gfx::RectF(50.0f, 110.0f, 700.0f, 14.0f),
       gfx::RectF(50.0f, 125.0f, 700.0f, 14.0f),
       gfx::RectF(50.0f, 170.0f, 200.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "BodyLine1BodyLine2");
  CheckParagraph(page->GetChildAtIndex(1u), "ShortClosing");

  const ui::AXNode* footer = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, footer);
  EXPECT_EQ(ax::mojom::Role::kSectionFooter, footer->GetRole());
  ASSERT_EQ(1u, footer->GetChildCount());
  EXPECT_EQ("42", footer->GetChildAtIndex(0u)->GetStringAttribute(
                      ax::mojom::StringAttribute::kName));
}

// Band sorting assumes left-to-right columns, so pages with right-to-left text
// keep stream order.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesSkipsPagesWithRightToLeftText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  // The footer is emitted first and the title last, around right-to-left body
  // text.
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.0f, 10.0f, 18.0f},
      {normal_style, normal_style, heading_style},
      MakeCharVector({"PageFooter", "RtlBody", "PageTitle"}),
      {gfx::RectF(50.0f, 950.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 200.0f, 300.0f, 14.0f),
       gfx::RectF(50.0f, 120.0f, 300.0f, 20.0f)},
      /*char_counts=*/{},
      {chrome_pdf::AccessibilityTextDirection::kLeftToRight,
       chrome_pdf::AccessibilityTextDirection::kRightToLeft,
       chrome_pdf::AccessibilityTextDirection::kLeftToRight});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  constexpr std::array<std::string_view, 3> kExpectedTexts = {
      "PageFooter", "RtlBody", "PageTitle"};
  for (size_t i = 0; i < kExpectedTexts.size(); ++i) {
    SCOPED_TRACE(::testing::Message() << "block index " << i);
    const ui::AXNode* block = page->GetChildAtIndex(i);
    ASSERT_NE(nullptr, block);
    ASSERT_GT(block->GetChildCount(), 0u);
    EXPECT_EQ(kExpectedTexts[i], block->GetChildAtIndex(0u)->GetStringAttribute(
                                     ax::mojom::StringAttribute::kName));
  }
}

// List items are children of their `kList`, not the page, so band sorting moves
// the whole list.
TEST_F(PdfAccessibilityTreeTest, HeuristicSortBlockNodesMovesListAsOneBlock) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // "Closing" is emitted before the list but sits below it.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "Closing", "•", "Item 1", "•", "Item 2"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(50.0f, 200.0f, 100.0f, 12.0f),  // "Closing"
          gfx::RectF(50.0f, 44.0f, 4.0f, 4.0f),      // Item 1 marker
          gfx::RectF(60.0f, 40.0f, 50.0f, 12.0f),    // "Item 1"
          gfx::RectF(50.0f, 57.0f, 4.0f, 4.0f),      // Item 2 marker
          gfx::RectF(60.0f, 53.0f, 50.0f, 12.0f),    // "Item 2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckUnorderedList(page->GetChildAtIndex(1u), {"Item 1", "Item 2"}, "• ");
  CheckParagraph(page->GetChildAtIndex(2u), "Closing");
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicSortBlockNodesByVerticalBandsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityTextStyleInfo normal_style = CreateNormalStyle();
  chrome_pdf::AccessibilityTextStyleInfo heading_style = CreateBoldStyle();
  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{9.0f, 9.0f, 10.0f, 10.0f, 10.0f, 10.0f, 18.0f, 9.0f,
                      10.0f, 9.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style,
       normal_style, heading_style, normal_style, normal_style, normal_style},
      MakeCharVector({"JournalHeader", "JournalFooter", "LeftColLine1",
                      "LeftColLine2", "RightColLine1", "RightColLine2",
                      "PaperTitle", "AuthorFootnote", "PaperAbstract",
                      "DOIHeader"}),
      {gfx::RectF(50.0f, 56.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 920.0f, 150.0f, 14.0f),
       gfx::RectF(50.0f, 470.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 485.0f, 200.0f, 14.0f),
       gfx::RectF(300.0f, 470.0f, 200.0f, 14.0f),
       gfx::RectF(300.0f, 485.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 120.0f, 500.0f, 20.0f),
       gfx::RectF(50.0f, 750.0f, 200.0f, 14.0f),
       gfx::RectF(50.0f, 250.0f, 500.0f, 14.0f),
       gfx::RectF(400.0f, 58.0f, 150.0f, 14.0f)});

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Without enhancements, blocks follow raw stream order.
  // Specifically, JournalFooter remains immediately after JournalHeader.
  const ui::AXNode* second_block = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, second_block);
  ASSERT_GT(second_block->GetChildCount(), 0u);
  EXPECT_EQ("JournalFooter",
            second_block->GetChildAtIndex(0u)->GetStringAttribute(
                ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableParagraphTableParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Table grid ruling lines: 2 rows x 3 cols.
  constexpr float kColumnBoundaries[] = {50.0f, 100.0f, 150.0f, 200.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "C1", "A2", "B2", "C2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(155.0f, 55.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(155.0f, 85.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),  // "Outro"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");

  CheckGridTable(page->GetChildAtIndex(1u),
                 {{"A1", "B1", "C1"}, {"A2", "B2", "C2"}});

  CheckParagraph(page->GetChildAtIndex(2u), "Outro");
}

// A labeled paragraph just above a table becomes the table's caption.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCaption) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1: Results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 160.0f, 12.0f),  // "Table 1: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "Table 1: Results",
                            {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kFromParagraph, 1);
}

// A caption ending in a footnote marker raised above its line is still a
// caption. The marker is the run just before the table, but the gap to the
// table starts below the rest of the line.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableCaptionEndingInRaisedMarker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{12.0f, 7.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      std::vector<chrome_pdf::AccessibilityTextStyleInfo>(6,
                                                          CreateNormalStyle()),
      MakeCharVector({"Table 1: Results", "1", "A1", "B1", "A2", "B2"}),
      {
          gfx::RectF(50.0f, 30.0f, 160.0f, 12.0f),  // "Table 1: Results"
          gfx::RectF(210.0f, 23.0f, 6.0f, 7.0f),    // "1", ending at the top
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "Table 1: Results1",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// A heading-styled caption keeps its last line, just above the table, instead
// of ending as if the line were the last on the page.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableMultiLineHeadingCaption) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"TABLE 1: BUDGETS", "BY PROGRAM", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 20.0f, 160.0f, 12.0f),  // "TABLE 1: BUDGETS"
          gfx::RectF(50.0f, 34.0f, 100.0f, 12.0f),  // "BY PROGRAM"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u),
                            "TABLE 1: BUDGETSBY PROGRAM",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// A heading-styled caption right after an ordered list, at normal line
// spacing, ends the list instead of joining its last item, so it can become the
// table's caption.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCaptionAfterOrderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First", "2. Second", "Table 1: Results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 8.0f, 80.0f, 12.0f),    // "1. First"
          gfx::RectF(50.0f, 22.0f, 80.0f, 12.0f),   // "2. Second"
          gfx::RectF(50.0f, 36.0f, 160.0f, 12.0f),  // "Table 1: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      },
      /*directions=*/{},
      {normal_style, normal_style, CreateBoldStyle(), normal_style,
       normal_style, normal_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"1. ", "2. "});
  CheckGridTableWithCaption(page->GetChildAtIndex(1u), "Table 1: Results",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// An all-caps caption that wraps onto a second line right after an ordered
// list ends the list and stays in one block, which becomes the table's caption.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableMultiLineHeadingCaptionAfterOrderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kRowBoundaries[] = {70.0f, 100.0f, 130.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kGridTableColumnBoundaries, kRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First", "2. Second", "TABLE 1: BUDGETS", "BY PROGRAM", "A1", "B1",
       "A2", "B2"},
      {
          gfx::RectF(50.0f, 8.0f, 80.0f, 12.0f),     // "1. First"
          gfx::RectF(50.0f, 22.0f, 80.0f, 12.0f),    // "2. Second"
          gfx::RectF(50.0f, 36.0f, 160.0f, 12.0f),   // "TABLE 1: BUDGETS"
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),   // "BY PROGRAM"
          gfx::RectF(55.0f, 75.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 75.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 105.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 105.0f, 40.0f, 12.0f),  // "B2"
      },
      /*directions=*/{},
      {normal_style, normal_style, bold_style, bold_style, normal_style,
       normal_style, normal_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckOrderedList(page->GetChildAtIndex(0u), {"First", "Second"},
                   {"1. ", "2. "});
  CheckGridTableWithCaption(page->GetChildAtIndex(1u),
                            "TABLE 1: BUDGETSBY PROGRAM",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// A bold, not all-caps caption that wraps onto a second line reads as body
// text, so right after an ordered list it joins the last item as a whole,
// rather than its last line splitting off as a heading.
// TODO(crbug.com/574033561): End the list before a caption like this too.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableMultiLineBoldCaptionAfterOrderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kRowBoundaries[] = {70.0f, 100.0f, 130.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kGridTableColumnBoundaries, kRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const chrome_pdf::AccessibilityTextStyleInfo bold_style = CreateBoldStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First", "2. Second", "Table 1: Results of the ", "annual survey",
       "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 8.0f, 80.0f, 12.0f),     // "1. First"
          gfx::RectF(50.0f, 22.0f, 80.0f, 12.0f),    // "2. Second"
          gfx::RectF(50.0f, 36.0f, 200.0f, 12.0f),   // "Table 1: Results..."
          gfx::RectF(50.0f, 50.0f, 110.0f, 12.0f),   // "annual survey"
          gfx::RectF(55.0f, 75.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 75.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 105.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 105.0f, 40.0f, 12.0f),  // "B2"
      },
      /*directions=*/{},
      {normal_style, normal_style, bold_style, bold_style, normal_style,
       normal_style, normal_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* list = page->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kList, list->GetRole());
  ASSERT_EQ(2u, list->GetChildCount());
  EXPECT_EQ("SecondTable 1: Results of the annual survey",
            list->GetChildAtIndex(1u)->GetTextContentUTF8());
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
}

// A heading-styled line above a table without a label like "Table 1" stays a
// heading instead of becoming the table's caption.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableHeadingAboveTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Budget Overview", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 150.0f, 12.0f),  // "Budget Overview"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      },
      /*directions=*/{},
      {CreateBoldStyle(), normal_style, normal_style, normal_style,
       normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  const ui::AXNode* heading = page->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading->GetRole());
  EXPECT_EQ(
      3, heading->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel));
  EXPECT_EQ("Budget Overview", heading->GetTextContentUTF8());
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
}

// A heading-styled line beside a table, rather than above it, is treated like
// the last line on the page and stays a paragraph.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableHeadingStyledBesideTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Budget Overview", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(160.0f, 55.0f, 150.0f, 12.0f),  // "Budget Overview"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
      },
      /*directions=*/{},
      {CreateBoldStyle(), normal_style, normal_style, normal_style,
       normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Budget Overview");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
}

// A caption styled like a heading becomes a caption instead of a heading, and
// isn't counted in heading metrics.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCaptionFromHeading) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  SetUpHeuristicAccessibilityTreeDetailed(
      /*font_sizes=*/{18.0f, 12.0f, 12.0f, 12.0f, 12.0f},
      {normal_style, normal_style, normal_style, normal_style, normal_style},
      MakeCharVector({"Table 2: Results", "A1", "B1", "A2", "B2"}),
      {
          gfx::RectF(50.0f, 20.0f, 160.0f, 20.0f),  // "Table 2: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "Table 2: Results",
                            {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kFromHeading, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeadingClassifier", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMax", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMin", 0);
}

// A label in a script without spaces between words, like Chinese, can still
// be a caption.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCaptionNonLatinLabel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"表2 实验结果", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 160.0f, 12.0f),  // "表2 实验结果"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "表2 实验结果",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// A label split across runs, like a bold "Table" followed by "1: Results", can
// still be a caption.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableCaptionLabelSplitAcrossRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const chrome_pdf::AccessibilityTextStyleInfo normal_style =
      CreateNormalStyle();
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table ", "1: Results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 50.0f, 12.0f),   // "Table "
          gfx::RectF(100.0f, 30.0f, 90.0f, 12.0f),  // "1: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      },
      /*directions=*/{},
      {CreateBoldStyle(), normal_style, normal_style, normal_style,
       normal_style, normal_style});
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "Table 1: Results",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// A caption that wraps onto a second line becomes the caption as a whole, even
// if the second line is indented.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCaptionWithHangingIndent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1: Results of the ", "annual survey", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 16.0f, 200.0f, 12.0f),  // "Table 1: Results..."
          gfx::RectF(70.0f, 30.0f, 110.0f, 12.0f),  // "annual survey"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u),
                            "Table 1: Results of the annual survey",
                            {{"A1", "B1"}, {"A2", "B2"}});
}

// Captions of 2 tables side by side that end up in one block aren't given to
// either table, since the block would hold both captions.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableSideBySideCaptions) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kSecondColumnBoundaries[] = {200.0f, 250.0f, 300.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  base::Extend(
      page_objects_.line_segments,
      CreateGridLineSegments(kSecondColumnBoundaries, kGridTableRowBoundaries));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1: Left ", "Table 2: Right", "A1", "B1", "A2", "B2", "C1", "D1",
       "C2", "D2"},
      {
          gfx::RectF(50.0f, 30.0f, 100.0f, 12.0f),   // "Table 1: Left "
          gfx::RectF(200.0f, 30.0f, 100.0f, 12.0f),  // "Table 2: Right"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(205.0f, 55.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(255.0f, 55.0f, 40.0f, 12.0f),   // "D1"
          gfx::RectF(205.0f, 85.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(255.0f, 85.0f, 40.0f, 12.0f),   // "D2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Table 1: Left Table 2: Right");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckGridTable(page->GetChildAtIndex(2u), {{"C1", "D1"}, {"C2", "D2"}});
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kAboveOtherTable, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoBlockAbove, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome", 2);
}

// Text referring to a table, rather than labeling it, isn't a caption.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoCaptionForSentence) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1 shows the results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 250.0f, 12.0f),  // "Table 1 shows..."
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Table 1 shows the results");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoLabelAndNumber, 1);
}

// A list item just above a table isn't a candidate caption role.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoCaptionForListItem) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"\xE2\x80\xA2 Table 1: Results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 170.0f, 12.0f),  // "• Table 1: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Table 1: Results"});
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNotCandidateRole, 1);
}

// A numbered paragraph, like "B.1.2 Results", isn't a caption.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableNoCaptionForNumberedParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"B.1.2 Results", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 30.0f, 130.0f, 12.0f),  // "B.1.2 Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "B.1.2 Results");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
}

// A label beside a table, rather than above it, isn't a caption, even if it
// comes just before the table's runs.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoCaptionBesideTable) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(160.0f, 55.0f, 60.0f, 12.0f),  // "Table 1"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Table 1");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoBlockAbove, 1);
}

// A label with other text between it and the table isn't a caption, even if
// that text comes after the table in text order.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoCaptionWithTextBetween) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1: Results", "A1", "B1", "A2", "B2", "Region"},
      {
          gfx::RectF(50.0f, 10.0f, 160.0f, 12.0f),  // "Table 1: Results"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
          gfx::RectF(50.0f, 30.0f, 60.0f, 12.0f),   // "Region"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Table 1: Results");
  CheckParagraph(page->GetChildAtIndex(1u), "Region");
  CheckGridTable(page->GetChildAtIndex(2u), {{"A1", "B1"}, {"A2", "B2"}});
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kHasTextInGap, 1);
}

// Between stacked tables, a label is the caption of the table below it only if
// the table above it also has a caption above it.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableStackedTableCaptions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kSecondRowBoundaries[] = {140.0f, 170.0f, 200.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  base::Extend(
      page_objects_.line_segments,
      CreateGridLineSegments(kGridTableColumnBoundaries, kSecondRowBoundaries));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Table 1: First", "A1", "B1", "A2", "B2", "Table 2: Second", "C1", "D1",
       "C2", "D2"},
      {
          gfx::RectF(50.0f, 30.0f, 140.0f, 12.0f),   // "Table 1: First"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(50.0f, 118.0f, 150.0f, 12.0f),  // "Table 2: Second"
          gfx::RectF(55.0f, 145.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(105.0f, 145.0f, 40.0f, 12.0f),  // "D1"
          gfx::RectF(55.0f, 175.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(105.0f, 175.0f, 40.0f, 12.0f),  // "D2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckGridTableWithCaption(page->GetChildAtIndex(0u), "Table 1: First",
                            {{"A1", "B1"}, {"A2", "B2"}});
  CheckGridTableWithCaption(page->GetChildAtIndex(1u), "Table 2: Second",
                            {{"C1", "D1"}, {"C2", "D2"}});
}

// Between stacked tables, a label isn't taken as the caption of the table below
// it if the table above it has no caption above it, since captions may be
// below the tables.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableStackedTablesWithCaptionsBelow) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kSecondRowBoundaries[] = {140.0f, 170.0f, 200.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  base::Extend(
      page_objects_.line_segments,
      CreateGridLineSegments(kGridTableColumnBoundaries, kSecondRowBoundaries));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "B1", "A2", "B2", "Table 1: First", "C1", "D1", "C2", "D2",
       "Table 2: Second"},
      {
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(50.0f, 118.0f, 140.0f, 12.0f),  // "Table 1: First"
          gfx::RectF(55.0f, 145.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(105.0f, 145.0f, 40.0f, 12.0f),  // "D1"
          gfx::RectF(55.0f, 175.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(105.0f, 175.0f, 40.0f, 12.0f),  // "D2"
          gfx::RectF(50.0f, 208.0f, 150.0f, 12.0f),  // "Table 2: Second"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  CheckGridTable(page->GetChildAtIndex(0u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckParagraph(page->GetChildAtIndex(1u), "Table 1: First");
  CheckGridTable(page->GetChildAtIndex(2u), {{"C1", "D1"}, {"C2", "D2"}});
  CheckParagraph(page->GetChildAtIndex(3u), "Table 2: Second");
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoBlockAbove, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kBelowUncaptionedTable, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome", 2);
}

// A label below and to the left of a table, outside the table's columns, isn't
// the caption of the next table below it.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableStackedTablesWithCaptionsBelowLeft) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kSecondRowBoundaries[] = {140.0f, 170.0f, 200.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  base::Extend(
      page_objects_.line_segments,
      CreateGridLineSegments(kGridTableColumnBoundaries, kSecondRowBoundaries));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "B1", "A2", "B2", "Table 1", "C1", "D1", "C2", "D2", "Table 2"},
      {
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(0.0f, 115.0f, 45.0f, 12.0f),    // "Table 1"
          gfx::RectF(55.0f, 145.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(105.0f, 145.0f, 40.0f, 12.0f),  // "D1"
          gfx::RectF(55.0f, 175.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(105.0f, 175.0f, 40.0f, 12.0f),  // "D2"
          gfx::RectF(0.0f, 205.0f, 45.0f, 12.0f),    // "Table 2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  CheckGridTable(page->GetChildAtIndex(0u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckParagraph(page->GetChildAtIndex(1u), "Table 1");
  CheckGridTable(page->GetChildAtIndex(2u), {{"C1", "D1"}, {"C2", "D2"}});
  CheckParagraph(page->GetChildAtIndex(3u), "Table 2");
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoBlockAbove, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome",
      TableCaptionOutcome::kNoHorizontalOverlap, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome", 2);
}

// Between stacked tables, a label that starts outside the columns of the table
// above it but runs under it isn't the caption of the table below it.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableStackedTablesWithLabelStartingOutsideTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kSecondRowBoundaries[] = {140.0f, 170.0f, 200.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  base::Extend(
      page_objects_.line_segments,
      CreateGridLineSegments(kGridTableColumnBoundaries, kSecondRowBoundaries));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "B1", "A2", "B2", "Table 1: ", "Summary", "C1", "D1", "C2", "D2"},
      {
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(0.0f, 118.0f, 45.0f, 12.0f),    // "Table 1: "
          gfx::RectF(45.0f, 118.0f, 80.0f, 12.0f),   // "Summary"
          gfx::RectF(55.0f, 145.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(105.0f, 145.0f, 40.0f, 12.0f),  // "D1"
          gfx::RectF(55.0f, 175.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(105.0f, 175.0f, 40.0f, 12.0f),  // "D2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckGridTable(page->GetChildAtIndex(0u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckParagraph(page->GetChildAtIndex(1u), "Table 1: Summary");
  CheckGridTable(page->GetChildAtIndex(2u), {{"C1", "D1"}, {"C2", "D2"}});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableEmptyCellAndSameLineRuns) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Table grid ruling lines: 2 rows x 2 cols. The top-left cell holds two runs
  // on one line, and the bottom-right cell is empty.
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "x", "B1", "A2"},
      {
          gfx::RectF(55.0f, 55.0f, 20.0f, 12.0f),   // "A1"
          gfx::RectF(78.0f, 55.0f, 15.0f, 12.0f),   // "x"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  // The top-left cell holds both runs, and the bottom-right cell is empty.
  const ui::AXNode* table = page->GetChildAtIndex(0u);
  CheckGridTable(table, {{"A1x", "B1"}, {"A2", ""}});

  // The two runs in the top-left cell are linked as previous and next on line.
  const ui::AXNode* static_text =
      table->GetChildAtIndex(0u)->GetChildAtIndex(0u)->GetChildAtIndex(0u);
  ASSERT_EQ(2u, static_text->GetChildCount());
  const ui::AXNode* first_inline_text_box = static_text->GetChildAtIndex(0u);
  const ui::AXNode* second_inline_text_box = static_text->GetChildAtIndex(1u);
  EXPECT_EQ(second_inline_text_box->id(),
            first_inline_text_box->GetIntAttribute(
                ax::mojom::IntAttribute::kNextOnLineId));
  EXPECT_EQ(first_inline_text_box->id(),
            second_inline_text_box->GetIntAttribute(
                ax::mojom::IntAttribute::kPreviousOnLineId));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableShapeMetrics) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Table grid ruling lines: 3 rows x 2 cols, so swapping rows and columns
  // fails. The top-left cell holds two runs, and the bottom-right cell is
  // empty.
  constexpr float kRowBoundaries[] = {50.0f, 80.0f, 110.0f, 140.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kGridTableColumnBoundaries, kRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "x", "B1", "A2", "B2", "A3"},
      {
          gfx::RectF(55.0f, 55.0f, 20.0f, 12.0f),   // "A1"
          gfx::RectF(78.0f, 55.0f, 15.0f, 12.0f),   // "x"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
          gfx::RectF(55.0f, 115.0f, 40.0f, 12.0f),  // "A3"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  CheckGridTable(page->GetChildAtIndex(0u),
                 {{"A1x", "B1"}, {"A2", "B2"}, {"A3", ""}});

  // 5 of 6 cells have text, and the longest cell is "A1x".
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCountPerPage", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableRowCount", 3, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableColumnCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TablePopulatedCellPercentage", 83, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableMaxCellLength", 3, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 5);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoTablesOnPage) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"First", "Second"}, {
                               gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                               gfx::RectF(50.0f, 30.0f, 100.0f, 12.0f),
                           });
  ASSERT_NE(nullptr, page);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCountPerPage", 0, 1);
  histogram_tester.ExpectTotalCount("Accessibility.PdfHeuristics.TableRowCount",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableColumnCount", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TablePopulatedCellPercentage", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableMaxCellLength", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 0);
}

// Pages with no text, such as scanned pages without OCR, don't record a table
// count.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableNoTextOnPage) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage({}, {});
  ASSERT_NE(nullptr, page);

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCountPerPage", 0);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableParagraphTableAtEndOfPage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Table grid ruling lines: 2 rows x 2 cols.
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  // Only "Intro" preceding the table, no text after the table.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),  // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
}

// An image after all the text goes in a new paragraph, not in a table that ends
// the page.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableAtEndOfPageRemainingImageInNewParagraph) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  constexpr gfx::RectF kImageBounds(50.0f, 130.0f, 50.0f, 50.0f);
  page_objects_.images.emplace_back(
      /*alt_text=*/"Logo", /*text_run_index=*/5, kImageBounds,
      /*page_object_index=*/0);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),  // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});

  const ui::AXNode* para = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, para);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  ASSERT_EQ(1u, para->GetChildCount());
  const ui::AXNode* image = para->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, image);
  EXPECT_EQ(ax::mojom::Role::kImage, image->GetRole());
  EXPECT_EQ("Logo",
            image->GetStringAttribute(ax::mojom::StringAttribute::kName));
  CompareRect(kImageBounds, image->data().relative_bounds.bounds);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableListTableList) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"•", "Item 1", "A1", "B1", "A2", "B2", "•", "Item 2"},
      {
          gfx::RectF(50.0f, 14.0f, 4.0f, 4.0f),     // Item 1 marker
          gfx::RectF(60.0f, 10.0f, 50.0f, 12.0f),   // "Item 1"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),  // "B2"
          gfx::RectF(50.0f, 134.0f, 4.0f, 4.0f),    // Item 2 marker
          gfx::RectF(60.0f, 130.0f, 50.0f, 12.0f),  // "Item 2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckUnorderedList(page->GetChildAtIndex(0u), {"Item 1"}, "• ");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckUnorderedList(page->GetChildAtIndex(2u), {"Item 2"}, "• ");
  // The table ends the first list, and the page end ends the second.
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kTable, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kPageEnd, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableDoesNotConfirmOrderedListBeforeIt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr float kColumnBoundaries[] = {45.0f, 100.0f, 150.0f};
  constexpr float kRowBoundaries[] = {55.0f, 80.0f, 105.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kColumnBoundaries, kRowBoundaries);

  // The first cell's "2." aligns with "1." but must not confirm a list.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"1. First", "2. A", "B1", "A2", "B2"},
      {
          gfx::RectF(50.0f, 40.0f, 40.0f, 12.0f),   // "1. First"
          gfx::RectF(50.0f, 57.0f, 40.0f, 12.0f),   // "2. A"
          gfx::RectF(105.0f, 57.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(50.0f, 82.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 82.0f, 40.0f, 12.0f),  // "B2"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "1. First");
  EXPECT_EQ(ax::mojom::Role::kTable, page->GetChildAtIndex(1u)->GetRole());
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableRejectsTableWithLink) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  chrome_pdf::AccessibilityLinkInfo link;
  link.url = "https://example.com";
  link.text_range.index = 1;
  link.text_range.count = 1;
  link.index_in_page = 0;
  link.bounds = gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f);
  page_objects_.links.push_back(std::move(link));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Intro", "A1", "B1", "A2", "B2", "Outro"},
                                {
                                    gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                                    gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kTable, page->GetChildAtIndex(i)->GetRole());
  }
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.GridTableCandidateOutcome",
      TableCandidateOutcome::kHasAnnotation, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableRejectsTableWithHighlight) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  chrome_pdf::AccessibilityHighlightInfo highlight;
  highlight.text_range.index = 1;
  highlight.text_range.count = 1;
  highlight.bounds = gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f);
  page_objects_.highlights.push_back(std::move(highlight));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Intro", "A1", "B1", "A2", "B2", "Outro"},
                                {
                                    gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                                    gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kTable, page->GetChildAtIndex(i)->GetRole());
  }
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.GridTableCandidateOutcome",
      TableCandidateOutcome::kHasAnnotation, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableRejectsTableWithFormGraphic) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_info_.bounds = gfx::Rect(0, 0, 800, 1000);

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  chrome_pdf::AccessibilityFormGraphicInfo graphic;
  graphic.text_range.index = 1;
  graphic.text_range.count = 1;
  graphic.bounds = gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f);
  page_objects_.graphics.push_back(std::move(graphic));

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Intro", "A1", "B1", "A2", "B2", "Outro"},
                                {
                                    gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                                    gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kTable, page->GetChildAtIndex(i)->GetRole());
  }
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.GridTableCandidateOutcome",
      TableCandidateOutcome::kHasAnnotation, 1);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableRejectsTableWithRightToLeftText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  // "A1" is right-to-left.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
      },
      {
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kRightToLeft,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
      });
  ASSERT_NE(nullptr, page);

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kTable, page->GetChildAtIndex(i)->GetRole());
  }
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableKeptWithRightToLeftTextOutsideTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  // Only "Outro", outside the table, is right-to-left.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
      },
      {
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kLeftToRight,
          chrome_pdf::AccessibilityTextDirection::kRightToLeft,
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  EXPECT_EQ(ax::mojom::Role::kTable, page->GetChildAtIndex(1u)->GetRole());
  CheckParagraph(page->GetChildAtIndex(2u), "Outro");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableFeatureDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {::features::kPdfAccessibilityHeuristicEnhancements,
           chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  page_objects_.segment_limits_exceeded.per_path = true;
  page_objects_.segment_limits_exceeded.per_page = true;

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Intro", "A1", "B1", "A2", "B2", "Outro"},
                                {
                                    gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                                    gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),
                                    gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),
                                    gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);

  for (size_t i = 0; i < page->GetChildCount(); ++i) {
    EXPECT_NE(ax::mojom::Role::kTable, page->GetChildAtIndex(i)->GetRole());
  }
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCountPerPage", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionTime", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCaptionOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 0);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicTableDetectionLimitExceededAndTime) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.segment_limits_exceeded.per_path = true;
  page_objects_.segment_limits_exceeded.per_page = true;
  // 1,001 horizontal ruling lines, 1 more than the per-direction limit.
  for (int i = 0; i <= 1000; ++i) {
    const float y = static_cast<float>(i) * 10.0f;
    page_objects_.line_segments.push_back(
        {gfx::PointF(0.0f, y), gfx::PointF(100.0f, y)});
  }

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"First", "Second"}, {
                               gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),
                               gfx::RectF(50.0f, 30.0f, 100.0f, 12.0f),
                           });
  ASSERT_NE(nullptr, page);

  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded",
      TableDetectionLimitExceeded::kMaxSegmentsPerPath, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded",
      TableDetectionLimitExceeded::kMaxSegmentsPerPage, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded",
      TableDetectionLimitExceeded::kMaxRulingLinesPerDirection, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded", 3);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionTime", 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCountPerPage", 0, 1);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableBackToBackTables) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Two 2x2 grids with no text between them. The second grid starts below the
  // first, so the grids don't touch.
  constexpr float kSecondTableRowBoundaries[] = {140.0f, 170.0f, 200.0f};
  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);
  std::ranges::copy(CreateGridLineSegments(kGridTableColumnBoundaries,
                                           kSecondTableRowBoundaries),
                    std::back_inserter(page_objects_.line_segments));

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "C1", "D1", "C2", "D2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(55.0f, 145.0f, 40.0f, 12.0f),   // "C1"
          gfx::RectF(105.0f, 145.0f, 40.0f, 12.0f),  // "D1"
          gfx::RectF(55.0f, 175.0f, 40.0f, 12.0f),   // "C2"
          gfx::RectF(105.0f, 175.0f, 40.0f, 12.0f),  // "D2"
          gfx::RectF(50.0f, 220.0f, 100.0f, 12.0f),  // "Outro"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(4u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckGridTable(page->GetChildAtIndex(2u), {{"C1", "D1"}, {"C2", "D2"}});
  CheckParagraph(page->GetChildAtIndex(3u), "Outro");

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCountPerPage", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableRowCount", 2, 2);
}

// Images in a table aren't added to its cells yet. The image goes in the
// paragraph after the table.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableImageInCell) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  constexpr gfx::RectF kImageBounds(55.0f, 85.0f, 20.0f, 20.0f);
  page_objects_.images.emplace_back(
      /*alt_text=*/"Logo", /*text_run_index=*/3, kImageBounds,
      /*page_object_index=*/0);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),  // "Outro"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});

  // The paragraph after the table holds the image and "Outro".
  const ui::AXNode* para = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, para);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  ASSERT_EQ(2u, para->GetChildCount());
  const ui::AXNode* image = para->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kImage, image->GetRole());
  EXPECT_EQ("Logo",
            image->GetStringAttribute(ax::mojom::StringAttribute::kName));
  const ui::AXNode* static_text = para->GetChildAtIndex(1u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ("Outro",
            static_text->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

// A link in a table cell, with text after the table, doesn't crash.
TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableLinkInCellDoesNotCrash) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f);
  link.url = kChromiumTestUrl;
  link.text_range.index = 2;  // "B1"
  link.text_range.count = 1;
  page_objects_.links.push_back(link);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),  // "Outro"
      });
  EXPECT_NE(nullptr, page);
}

// A link that starts before a table and covers all of it, with text after the
// table, doesn't crash. The link keeps all of its text.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableLinkFromParagraphThroughTable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  page_objects_.line_segments = CreateGridLineSegments(
      kGridTableColumnBoundaries, kGridTableRowBoundaries);

  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(50.0f, 10.0f, 100.0f, 90.0f);
  link.url = kChromiumTestUrl;
  link.text_range.index = 0;  // "Intro"
  link.text_range.count = 5;  // Through "B2".
  page_objects_.links.push_back(link);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Intro", "A1", "B1", "A2", "B2", "Outro"},
      {
          gfx::RectF(50.0f, 10.0f, 100.0f, 12.0f),   // "Intro"
          gfx::RectF(55.0f, 55.0f, 40.0f, 12.0f),    // "A1"
          gfx::RectF(105.0f, 55.0f, 40.0f, 12.0f),   // "B1"
          gfx::RectF(55.0f, 85.0f, 40.0f, 12.0f),    // "A2"
          gfx::RectF(105.0f, 85.0f, 40.0f, 12.0f),   // "B2"
          gfx::RectF(50.0f, 130.0f, 100.0f, 12.0f),  // "Outro"
      });
  ASSERT_NE(nullptr, page);
  ASSERT_GT(page->GetChildCount(), 0u);

  const ui::AXNode* para = page->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para->GetRole());
  ASSERT_GT(para->GetChildCount(), 0u);
  const ui::AXNode* link_node = para->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  EXPECT_EQ("IntroA1B1A2B2",
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableBandSortReordersBlocks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // Table ruling lines at y = 200..260.
  constexpr float kRowBoundaries[] = {200.0f, 230.0f, 260.0f};
  page_objects_.line_segments =
      CreateGridLineSegments(kGridTableColumnBoundaries, kRowBoundaries);

  // Text runs in stream order: the table (y=200), then "Intro" (y=50, above
  // the table), then "Closing" (y=400, below the table).
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "B1", "A2", "B2", "Intro", "Closing"},
      {
          gfx::RectF(55.0f, 205.0f, 40.0f, 12.0f),   // "A1"
          gfx::RectF(105.0f, 205.0f, 40.0f, 12.0f),  // "B1"
          gfx::RectF(55.0f, 235.0f, 40.0f, 12.0f),   // "A2"
          gfx::RectF(105.0f, 235.0f, 40.0f, 12.0f),  // "B2"
          gfx::RectF(50.0f, 50.0f, 100.0f, 12.0f),   // "Intro" (above table)
          gfx::RectF(50.0f, 400.0f, 100.0f, 12.0f),  // "Closing" (below table)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(3u, page->GetChildCount());

  // Band sort restores vertical reading order: Intro (y=50), Table (y=200),
  // Closing (y=400).
  CheckParagraph(page->GetChildAtIndex(0u), "Intro");
  CheckGridTable(page->GetChildAtIndex(1u), {{"A1", "B1"}, {"A2", "B2"}});
  CheckParagraph(page->GetChildAtIndex(2u), "Closing");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableSuperscriptScopedToCell) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 2 rows x 3 cols so swapped row and column logic fails.
  constexpr auto kColumnBoundaries =
      std::to_array<float>({50.0f, 100.0f, 150.0f, 200.0f});
  page_objects_.line_segments =
      CreateGridLineSegments(kColumnBoundaries, kGridTableRowBoundaries);

  // Row 0 checks `previous_run`: "1" in (0, 0) is emitted after (0, 1) and
  // (0, 2) and must match "Foot" in its own cell, while "2" in (0, 2) sits
  // right across the x=150 border from "Near" in (0, 1) and must not match.
  // Row 1 checks `next_run`: "3" in (1, 0) precedes "Note" in its own cell
  // with (1, 1) and (1, 2) emitted in between, while "4" in (1, 1) sits right
  // across the x=150 border from "C2" in (1, 2) and must not match.
  const std::vector<std::string> words = {"Foot", "Near", "2",  "1",
                                          "3",    "4",    "C2", "Note"};
  const std::vector<float> font_sizes = {12.0f, 12.0f, 8.0f,  8.0f,
                                         8.0f,  8.0f,  12.0f, 12.0f};
  const std::vector<chrome_pdf::AccessibilityTextStyleInfo> styles(
      words.size(), CreateNormalStyle());
  SetUpHeuristicAccessibilityTreeDetailed(
      font_sizes, styles, MakeCharVector(words),
      {
          gfx::RectF(55.0f, 55.0f, 30.0f, 12.0f),   // "Foot" in (0, 0)
          gfx::RectF(120.0f, 55.0f, 28.0f, 12.0f),  // "Near" in (0, 1)
          gfx::RectF(152.0f, 53.0f, 5.0f, 6.0f),    // "2" in (0, 2)
          gfx::RectF(85.0f, 53.0f, 5.0f, 6.0f),     // "1" in (0, 0)
          gfx::RectF(55.0f, 83.0f, 5.0f, 6.0f),     // "3" in (1, 0)
          gfx::RectF(143.0f, 83.0f, 5.0f, 6.0f),    // "4" in (1, 1)
          gfx::RectF(152.0f, 85.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
          gfx::RectF(62.0f, 85.0f, 30.0f, 12.0f),   // "Note" in (1, 0)
      });

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_NE(nullptr, pdf_root);
  ASSERT_EQ(2u, pdf_root->GetChildCount());
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  EXPECT_EQ(2, table->GetTableDomRowCount());
  EXPECT_EQ(3, table->GetTableDomColCount());
  ASSERT_EQ(2u, table->GetChildCount());
  const ui::AXNode* first_row = table->GetChildAtIndex(0u);
  const ui::AXNode* second_row = table->GetChildAtIndex(1u);
  ASSERT_EQ(3u, first_row->GetChildCount());
  ASSERT_EQ(3u, second_row->GetChildCount());

  CheckSameLineCellRuns(first_row->GetChildAtIndex(0u),
                        {{"Foot", ax::mojom::TextPosition::kNone},
                         {"1", ax::mojom::TextPosition::kSuperscript}});
  CheckSameLineCellRuns(first_row->GetChildAtIndex(1u),
                        {{"Near", ax::mojom::TextPosition::kNone}});
  CheckSameLineCellRuns(first_row->GetChildAtIndex(2u),
                        {{"2", ax::mojom::TextPosition::kNone}});

  CheckSameLineCellRuns(second_row->GetChildAtIndex(0u),
                        {{"3", ax::mojom::TextPosition::kSuperscript},
                         {"Note", ax::mojom::TextPosition::kNone}});
  CheckSameLineCellRuns(second_row->GetChildAtIndex(1u),
                        {{"4", ax::mojom::TextPosition::kNone}});
  CheckSameLineCellRuns(second_row->GetChildAtIndex(2u),
                        {{"C2", ax::mojom::TextPosition::kNone}});
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCellMultipleParagraphs) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  // 2 rows x 3 cols so swapped row and column logic fails.
  constexpr auto kCols = std::to_array<float>({50.0f, 180.0f, 310.0f, 440.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 180.0f, 220.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  // Cell (0, 0) has two paragraphs separated by a large vertical gap, emitted
  // interleaved with (0, 1) and (0, 2). Cell (0, 1) has a wrapped two-line
  // paragraph followed by a gap and a second paragraph. Cell (0, 2) wraps
  // across two normal-spaced lines and stays a plain `kStaticText`.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"First para", "Para one ", "Wrapped ", "wrapped", "line", "Second para",
       "Para two", "A2", "B2", "C2"},
      {
          gfx::RectF(55.0f, 55.0f, 80.0f, 12.0f),    // "First para" in (0, 0)
          gfx::RectF(185.0f, 55.0f, 80.0f, 12.0f),   // "Para one " in (0, 1)
          gfx::RectF(315.0f, 55.0f, 60.0f, 12.0f),   // "Wrapped " in (0, 2)
          gfx::RectF(185.0f, 69.0f, 60.0f, 12.0f),   // "wrapped" in (0, 1)
          gfx::RectF(315.0f, 69.0f, 40.0f, 12.0f),   // "line" in (0, 2)
          gfx::RectF(55.0f, 95.0f, 80.0f, 12.0f),    // "Second para" in (0, 0)
          gfx::RectF(185.0f, 109.0f, 70.0f, 12.0f),  // "Para two" in (0, 1)
          gfx::RectF(55.0f, 190.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(185.0f, 190.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
          gfx::RectF(315.0f, 190.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  EXPECT_EQ(2, table->GetTableDomRowCount());
  EXPECT_EQ(3, table->GetTableDomColCount());

  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(2u, cell_0_0->GetChildCount());
  CheckParagraph(cell_0_0->GetChildAtIndex(0u), "First para");
  CheckParagraph(cell_0_0->GetChildAtIndex(1u), "Second para");

  const ui::AXNode* cell_0_1 = GetGridTableCell(table, 0u, 1u);
  ASSERT_NE(nullptr, cell_0_1);
  ASSERT_EQ(2u, cell_0_1->GetChildCount());
  CheckParagraph(cell_0_1->GetChildAtIndex(0u), "Para one wrapped");
  CheckParagraph(cell_0_1->GetChildAtIndex(1u), "Para two");

  CheckPlainCell(GetGridTableCell(table, 0u, 2u), "Wrapped line");
  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
  CheckPlainCell(GetGridTableCell(table, 1u, 2u), "C2");

  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kMultipleParagraphs, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 4);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 6);
}

TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableCellParagraphsUsePageLineSpacing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr auto kCols = std::to_array<float>({50.0f, 200.0f, 350.0f});
  constexpr auto kRows = std::to_array<float>({110.0f, 200.0f, 240.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  // The body paragraph's 15pt line spacing sets the page's paragraph spacing
  // threshold to 18pt. In cell (0, 0), the 16pt line spacing stays in one
  // paragraph, though it is above the 14.4pt fallback for 12pt runs, and the
  // 30pt gap starts a second paragraph.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Body line one ", "Body line two ", "Body line three ",
       "Body line four ", "Body line five ", "Body line six", "Cell line one ",
       "B1", "cell line two", "Cell para two", "A2", "B2"},
      {
          gfx::RectF(50.0f, 10.0f, 300.0f, 12.0f),
          gfx::RectF(50.0f, 25.0f, 300.0f, 12.0f),
          gfx::RectF(50.0f, 40.0f, 300.0f, 12.0f),
          gfx::RectF(50.0f, 55.0f, 300.0f, 12.0f),
          gfx::RectF(50.0f, 70.0f, 300.0f, 12.0f),
          gfx::RectF(50.0f, 85.0f, 300.0f, 12.0f),
          gfx::RectF(55.0f, 115.0f, 120.0f, 12.0f),  // "Cell line one " (0, 0)
          gfx::RectF(205.0f, 115.0f, 30.0f, 12.0f),  // "B1" in (0, 1)
          gfx::RectF(55.0f, 131.0f, 120.0f, 12.0f),  // "cell line two" (0, 0)
          gfx::RectF(55.0f, 161.0f, 120.0f, 12.0f),  // "Cell para two" (0, 0)
          gfx::RectF(55.0f, 205.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(205.0f, 205.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  CheckParagraph(page->GetChildAtIndex(0u),
                 "Body line one Body line two Body line three Body line four "
                 "Body line five Body line six");

  const ui::AXNode* table = page->GetChildAtIndex(1u);
  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(2u, cell_0_0->GetChildCount());
  CheckParagraph(cell_0_0->GetChildAtIndex(0u), "Cell line one cell line two");
  CheckParagraph(cell_0_0->GetChildAtIndex(1u), "Cell para two");

  CheckPlainCell(GetGridTableCell(table, 0u, 1u), "B1");
  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCellUnorderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});
  base::HistogramTester histogram_tester;

  // 2 rows x 3 cols so swapped row and column logic fails.
  constexpr auto kCols = std::to_array<float>({50.0f, 180.0f, 310.0f, 440.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 140.0f, 180.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  // Cell (0, 1) holds a combined unordered list and cell (0, 2) holds a
  // standalone bullet list, emitted interleaved row by row. Cell (0, 2)'s
  // longer first item sits between cell (0, 1)'s items in stream order, so
  // per-cell char counting keeps (0, 1)'s length ratio at 100%.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Header", "• Cats", "•", "Long item", "• Dogs", "•", "Two", "A2", "B2",
       "C2"},
      {
          gfx::RectF(55.0f, 55.0f, 60.0f, 12.0f),    // "Header" in (0, 0)
          gfx::RectF(185.0f, 55.0f, 60.0f, 12.0f),   // "• Cats" in (0, 1)
          gfx::RectF(315.0f, 55.0f, 10.0f, 12.0f),   // "•" in (0, 2)
          gfx::RectF(330.0f, 55.0f, 90.0f, 12.0f),   // "Long item" in (0, 2)
          gfx::RectF(185.0f, 69.0f, 60.0f, 12.0f),   // "• Dogs" in (0, 1)
          gfx::RectF(315.0f, 69.0f, 10.0f, 12.0f),   // "•" in (0, 2)
          gfx::RectF(330.0f, 69.0f, 40.0f, 12.0f),   // "Two" in (0, 2)
          gfx::RectF(55.0f, 150.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(185.0f, 150.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
          gfx::RectF(315.0f, 150.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  EXPECT_EQ(2, table->GetTableDomRowCount());
  EXPECT_EQ(3, table->GetTableDomColCount());

  CheckPlainCell(GetGridTableCell(table, 0u, 0u), "Header");

  const ui::AXNode* cell_0_1 = GetGridTableCell(table, 0u, 1u);
  ASSERT_NE(nullptr, cell_0_1);
  ASSERT_EQ(1u, cell_0_1->GetChildCount());
  CheckUnorderedList(cell_0_1->GetChildAtIndex(0u), {"Cats", "Dogs"});

  const ui::AXNode* cell_0_2 = GetGridTableCell(table, 0u, 2u);
  ASSERT_NE(nullptr, cell_0_2);
  ASSERT_EQ(1u, cell_0_2->GetChildCount());
  CheckUnorderedList(cell_0_2->GetChildAtIndex(0u), {"Long item", "Two"});

  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
  CheckPlainCell(GetGridTableCell(table, 1u, 2u), "C2");

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kCellEnd, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 100, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListLastItemLengthRatio", 33, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kListOnly, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 4);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 6);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCellOrderedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});
  base::HistogramTester histogram_tester;

  constexpr auto kCols = std::to_array<float>({50.0f, 180.0f, 310.0f, 440.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 140.0f, 180.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  // Cell (0, 0) starts with plain text followed by an ordered list whose first
  // item is bold before a normal second item, testing `CellHasMultipleBlocks()`
  // lookahead deduplication and heading-skip in
  // `ContinuesOrConfirmsOrderedList()`. Cell (0, 1) has an indented ordered
  // item wrapping back left onto an all-caps line while "Side" in (0, 2) sits
  // on the same line, testing `GetLineRightEdgeForSubset()` and heading-skip in
  // `IsOrderedListStartConfirmed()` and `BreakAtListBoundary()`. Cell (0, 2)
  // has a single unconfirmed "1. Only" that stays plain text.
  const std::vector<std::string> words = {
      "Steps:",    "1. First ", "1. Only ", "1. First", "WRAPS", "Side",
      "2. Second", "2. Next",   "A2",       "B2",       "C2",
  };
  std::vector<chrome_pdf::AccessibilityTextStyleInfo> styles(
      words.size(), CreateNormalStyle());
  styles[3] = CreateBoldStyle();

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      words,
      {
          gfx::RectF(55.0f, 55.0f, 50.0f, 12.0f),    // "Steps:" in (0, 0)
          gfx::RectF(195.0f, 55.0f, 110.0f, 12.0f),  // "1. First " in (0, 1)
          gfx::RectF(315.0f, 55.0f, 80.0f, 12.0f),   // "1. Only " in (0, 2)
          gfx::RectF(55.0f, 69.0f, 80.0f, 12.0f),    // "1. First" in (0, 0)
          gfx::RectF(185.0f, 69.0f, 60.0f, 12.0f),   // "WRAPS" in (0, 1)
          gfx::RectF(315.0f, 69.0f, 115.0f, 12.0f),  // "Side" in (0, 2)
          gfx::RectF(55.0f, 83.0f, 90.0f, 12.0f),    // "2. Second" in (0, 0)
          gfx::RectF(195.0f, 83.0f, 70.0f, 12.0f),   // "2. Next" in (0, 1)
          gfx::RectF(55.0f, 150.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(185.0f, 150.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
          gfx::RectF(315.0f, 150.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
      },
      /*directions=*/{}, styles);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(2u, cell_0_0->GetChildCount());
  CheckParagraph(cell_0_0->GetChildAtIndex(0u), "Steps:");
  CheckOrderedList(cell_0_0->GetChildAtIndex(1u), {"First", "Second"},
                   {"1. ", "2. "});

  const ui::AXNode* cell_0_1 = GetGridTableCell(table, 0u, 1u);
  ASSERT_NE(nullptr, cell_0_1);
  ASSERT_EQ(1u, cell_0_1->GetChildCount());
  CheckOrderedList(cell_0_1->GetChildAtIndex(0u), {"First WRAPS", "Next"},
                   {"1. ", "2. "});

  CheckPlainCell(GetGridTableCell(table, 0u, 2u), "1. Only Side");
  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
  CheckPlainCell(GetGridTableCell(table, 1u, 2u), "C2");

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kCellEnd, 2);
  // Lookahead is recorded once per candidate start (cells (0, 0) and (0, 1)),
  // not duplicated by `CellHasMultipleBlocks()`.
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kParagraphAndList, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kListOnly, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 4);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 6);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCellNestedList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});
  base::HistogramTester histogram_tester;

  constexpr auto kCols = std::to_array<float>({50.0f, 200.0f, 320.0f, 440.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 150.0f, 190.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"• Parent", "B1", "– Child A", "– Child B", "• Sibling", "C1", "A2",
       "B2", "C2"},
      {
          gfx::RectF(55.0f, 55.0f, 80.0f, 12.0f),    // "• Parent" in (0, 0)
          gfx::RectF(205.0f, 55.0f, 30.0f, 12.0f),   // "B1" in (0, 1)
          gfx::RectF(85.0f, 69.0f, 90.0f, 12.0f),    // "– Child A" in (0, 0)
          gfx::RectF(85.0f, 83.0f, 90.0f, 12.0f),    // "– Child B" in (0, 0)
          gfx::RectF(55.0f, 97.0f, 80.0f, 12.0f),    // "• Sibling" in (0, 0)
          gfx::RectF(325.0f, 55.0f, 30.0f, 12.0f),   // "C1" in (0, 2)
          gfx::RectF(55.0f, 160.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(205.0f, 160.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
          gfx::RectF(325.0f, 160.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(1u, cell_0_0->GetChildCount());

  const ui::AXNode* outer_list = cell_0_0->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kList, outer_list->GetRole());
  EXPECT_EQ("ul", outer_list->GetStringAttribute(
                      ax::mojom::StringAttribute::kHtmlTag));
  ASSERT_EQ(2u, outer_list->GetChildCount());

  const ui::AXNode* nested_list =
      CheckListItemWithNestedList(outer_list->GetChildAtIndex(0u), "Parent");
  ASSERT_NE(nullptr, nested_list);
  CheckUnorderedList(nested_list, {"Child A", "Child B"}, "– ");
  CheckListItem(outer_list->GetChildAtIndex(1u), "Sibling");

  CheckPlainCell(GetGridTableCell(table, 0u, 1u), "B1");
  CheckPlainCell(GetGridTableCell(table, 0u, 2u), "C1");
  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
  CheckPlainCell(GetGridTableCell(table, 1u, 2u), "C2");

  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason",
      ListEndReason::kShallowerMarker, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kCellEnd, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListMaxNestingDepth", 2, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kListOnly, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 5);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 6);
}

TEST_F(PdfAccessibilityTreeTest, HeuristicGridTableCellListWithParagraphs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});
  base::HistogramTester histogram_tester;

  constexpr auto kCols = std::to_array<float>({50.0f, 180.0f, 310.0f, 440.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 180.0f, 220.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  // Cell (0, 1) mixes an intro paragraph, an unordered list, and an outdented
  // outro paragraph, so both surrounding paragraphs wrap in `kParagraph`.
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"A1", "Intro:", "C1", "• Alpha", "• Beta", "Outro", "A2", "B2", "C2"},
      {
          gfx::RectF(55.0f, 55.0f, 30.0f, 12.0f),    // "A1" in (0, 0)
          gfx::RectF(185.0f, 55.0f, 60.0f, 12.0f),   // "Intro:" in (0, 1)
          gfx::RectF(315.0f, 55.0f, 30.0f, 12.0f),   // "C1" in (0, 2)
          gfx::RectF(195.0f, 69.0f, 60.0f, 12.0f),   // "• Alpha" in (0, 1)
          gfx::RectF(195.0f, 83.0f, 60.0f, 12.0f),   // "• Beta" in (0, 1)
          gfx::RectF(185.0f, 97.0f, 50.0f, 12.0f),   // "Outro" in (0, 1)
          gfx::RectF(55.0f, 190.0f, 30.0f, 12.0f),   // "A2" in (1, 0)
          gfx::RectF(185.0f, 190.0f, 30.0f, 12.0f),  // "B2" in (1, 1)
          gfx::RectF(315.0f, 190.0f, 30.0f, 12.0f),  // "C2" in (1, 2)
      });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  CheckPlainCell(GetGridTableCell(table, 0u, 0u), "A1");

  const ui::AXNode* cell_0_1 = GetGridTableCell(table, 0u, 1u);
  ASSERT_NE(nullptr, cell_0_1);
  ASSERT_EQ(3u, cell_0_1->GetChildCount());
  CheckParagraph(cell_0_1->GetChildAtIndex(0u), "Intro:");
  CheckUnorderedList(cell_0_1->GetChildAtIndex(1u), {"Alpha", "Beta"});
  CheckParagraph(cell_0_1->GetChildAtIndex(2u), "Outro");

  CheckPlainCell(GetGridTableCell(table, 0u, 2u), "C1");
  CheckPlainCell(GetGridTableCell(table, 1u, 0u), "A2");
  CheckPlainCell(GetGridTableCell(table, 1u, 1u), "B2");
  CheckPlainCell(GetGridTableCell(table, 1u, 2u), "C2");

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ListEndReason", ListEndReason::kOutdent, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kParagraphAndList, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 5);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableCellTextContent", 6);
}

// An unconfirmed ordered marker on line 2+ of a plain single-block cell still
// records the lookahead limit overflow in OrderedListLookaheadLines.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableCellPlainCellLookaheadLimit) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr auto kCols = std::to_array<float>({50.0f, 200.0f, 350.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 350.0f, 390.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  std::vector<std::string> words = {"Notes:"};
  std::vector<gfx::RectF> bounds = {gfx::RectF(55.0f, 55.0f, 50.0f, 12.0f)};
  AppendUnconfirmedOrderedItem(words, bounds, /*y=*/69.0f);
  words.insert(words.end(), {"B1", "A2", "B2"});
  bounds.insert(bounds.end(), {
                                  gfx::RectF(205.0f, 55.0f, 30.0f, 12.0f),
                                  gfx::RectF(55.0f, 360.0f, 30.0f, 12.0f),
                                  gfx::RectF(205.0f, 360.0f, 30.0f, 12.0f),
                              });

  const ui::AXNode* page = SetUpUniformHeuristicPage(words, bounds);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(1u, cell_0_0->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            cell_0_0->GetChildAtIndex(0u)->GetRole());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 4);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 50, 1);
}

// Two unconfirmed ordered markers followed by a paragraph gap each record
// lookahead once, even though the cell's runs are checked twice: once to find
// the gap, then again while building its paragraphs.
TEST_F(PdfAccessibilityTreeTest,
       HeuristicGridTableCellLookaheadRecordedOncePerMarker) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  constexpr auto kCols = std::to_array<float>({50.0f, 200.0f, 350.0f});
  constexpr auto kRows = std::to_array<float>({50.0f, 650.0f, 690.0f});
  page_objects_.line_segments = CreateGridLineSegments(kCols, kRows);

  std::vector<std::string> words = {"Notes:"};
  std::vector<gfx::RectF> bounds = {gfx::RectF(55.0f, 55.0f, 50.0f, 12.0f)};
  float y = AppendUnconfirmedOrderedItem(words, bounds, /*y=*/69.0f);
  y = AppendUnconfirmedOrderedItem(words, bounds, y);
  // A large gap starts a second paragraph.
  words.insert(words.end(), {"Later paragraph", "B1", "A2", "B2"});
  bounds.insert(bounds.end(), {
                                  gfx::RectF(55.0f, y + 30.0f, 100.0f, 12.0f),
                                  gfx::RectF(205.0f, 55.0f, 30.0f, 12.0f),
                                  gfx::RectF(55.0f, 660.0f, 30.0f, 12.0f),
                                  gfx::RectF(205.0f, 660.0f, 30.0f, 12.0f),
                              });

  const ui::AXNode* page = SetUpUniformHeuristicPage(words, bounds);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  const ui::AXNode* table = page->GetChildAtIndex(0u);
  const ui::AXNode* cell_0_0 = GetGridTableCell(table, 0u, 0u);
  ASSERT_NE(nullptr, cell_0_0);
  ASSERT_EQ(2u, cell_0_0->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kParagraph,
            cell_0_0->GetChildAtIndex(0u)->GetRole());
  CheckParagraph(cell_0_0->GetChildAtIndex(1u), "Later paragraph");

  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kMultipleParagraphs, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.TableCellTextContent",
      TableCellTextContent::kPlainText, 3);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", 50, 2);
}

class PdfAccessibilityTreeSplitTextRunsTest
    : public PdfAccessibilityTreeTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool HeuristicEnhancementsEnabled() const { return GetParam(); }

  // Returns the names of the inline text boxes under `node`, in tree order.
  static std::vector<std::string> GetInlineTextBoxNames(
      const ui::AXNode* node) {
    std::vector<std::string> names;
    if (node->GetRole() == ax::mojom::Role::kInlineTextBox) {
      names.push_back(
          node->GetStringAttribute(ax::mojom::StringAttribute::kName));
    }
    for (size_t i = 0; i < node->GetChildCount(); ++i) {
      std::ranges::move(GetInlineTextBoxNames(node->GetChildAtIndex(i)),
                        std::back_inserter(names));
    }
    return names;
  }

  // Returns the first link node under `node` in tree order, or nullptr.
  static const ui::AXNode* FindFirstLink(const ui::AXNode* node) {
    if (node->GetRole() == ax::mojom::Role::kLink) {
      return node;
    }
    for (size_t i = 0; i < node->GetChildCount(); ++i) {
      if (const ui::AXNode* link = FindFirstLink(node->GetChildAtIndex(i))) {
        return link;
      }
    }
    return nullptr;
  }
};

TEST_P(PdfAccessibilityTreeSplitTextRunsTest, SplitsAtVerticalDivider) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates(
      {{::features::kPdfAccessibilityHeuristicEnhancements,
        HeuristicEnhancementsEnabled()},
       {chrome_pdf::features::kPdfTags, false}});

  // Each character is 10 px wide, so the space between "Left" and "Right"
  // spans x = 140 to 150. A vertical line runs through it.
  page_objects_.line_segments = {
      {gfx::PointF(145.0f, 95.0f), gfx::PointF(145.0f, 117.0f)},
  };
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Left Right"}, {gfx::RectF(100.0f, 100.0f, 100.0f, 12.0f)});
  ASSERT_NE(nullptr, page);

  if (HeuristicEnhancementsEnabled()) {
    EXPECT_THAT(GetInlineTextBoxNames(page),
                testing::ElementsAre("Left ", "Right"));
  } else {
    EXPECT_THAT(GetInlineTextBoxNames(page),
                testing::ElementsAre("Left Right"));
  }
}

TEST_P(PdfAccessibilityTreeSplitTextRunsTest, RemapsLinkAfterSplitRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates(
      {{::features::kPdfAccessibilityHeuristicEnhancements,
        HeuristicEnhancementsEnabled()},
       {chrome_pdf::features::kPdfTags, false}});

  // The vertical line splits "Left Right" into two runs, so the link on the
  // next run must shift from run 1 to run 2.
  page_objects_.line_segments = {
      {gfx::PointF(145.0f, 95.0f), gfx::PointF(145.0f, 117.0f)},
  };
  chrome_pdf::AccessibilityLinkInfo link;
  link.url = kChromiumTestUrl;
  link.bounds = gfx::RectF(100.0f, 200.0f, 40.0f, 12.0f);
  link.text_range = {.index = 1, .count = 1};
  page_objects_.links.push_back(link);
  const ui::AXNode* page = SetUpUniformHeuristicPage(
      {"Left Right", "Next"}, {gfx::RectF(100.0f, 100.0f, 100.0f, 12.0f),
                               gfx::RectF(100.0f, 200.0f, 40.0f, 12.0f)});
  ASSERT_NE(nullptr, page);

  const ui::AXNode* link_node = FindFirstLink(page);
  ASSERT_NE(nullptr, link_node);
  EXPECT_THAT(GetInlineTextBoxNames(link_node), testing::ElementsAre("Next"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PdfAccessibilityTreeSplitTextRunsTest,
                         testing::Bool());

class PdfAccessibilityTreeHeaderFooterRepetitionTest
    : public PdfAccessibilityTreeTest {
 protected:
  void SetUp() override {
    PdfAccessibilityTreeTest::SetUp();
    page_info_.bounds = gfx::Rect(0, 0, 800, 1000);
  }

  // Adds a page with small `header` and `footer` text in the page margins.
  void AddPage(uint32_t page_index,
               const std::string& header,
               const std::string& footer) {
    CustomCharData char_data =
        MakeCharVector({header, kLongBodyText, "body2", "body3", footer});
    const std::vector<float> font_sizes = {8.0f, 10.0f, 10.0f, 10.0f, 8.0f};
    const std::vector<gfx::RectF> bounds = {
        gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
        gfx::RectF(50.0f, 200.0f, 200.0f, 15.0f),
        gfx::RectF(50.0f, 220.0f, 200.0f, 15.0f),
        gfx::RectF(50.0f, 240.0f, 200.0f, 15.0f),
        gfx::RectF(50.0f, 960.0f, 100.0f, 12.0f),
    };
    std::vector<chrome_pdf::AccessibilityTextRunInfo> runs;
    for (size_t i = 0; i < font_sizes.size(); ++i) {
      chrome_pdf::AccessibilityTextRunInfo run = FirstTextRun();
      run.style = CreateNormalStyle();
      run.style.font_size = font_sizes[i];
      run.bounds = bounds[i];
      run.len = char_data.char_counts[i];
      runs.push_back(run);
    }
    page_info_.page_index = page_index;
    page_info_.text_run_count = runs.size();
    page_info_.char_count = char_data.chars.size();
    pdf_accessibility_tree_->SetAccessibilityPageInfo(
        page_info_, runs, char_data.chars, page_objects_);
    WaitForThreadTasks();
    WaitForThreadDelayedTasks();
  }
};

TEST_F(PdfAccessibilityTreeHeaderFooterRepetitionTest, RecordsPerRole) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/3u, /*is_tagged=*/false);
  AddPage(0u, "Running Title", "Page 1 of 3");
  AddPage(1u, "Running Title", "Page 2 of 3");
  // No samples should be emitted until the final page arrives.
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeaderRepetition", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.FooterRepetition", 0);

  AddPage(2u, "Appendix", "Page 3 of 3");

  // Headers: "Running Title" repeats exactly; "Appendix" is unique.
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeaderRepetition", 3);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.HeaderRepetition",
      HeaderFooterRepetition::kRepeating, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.HeaderRepetition",
      HeaderFooterRepetition::kUnique, 1);

  // Footers: page numbers differ only in digits.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.FooterRepetition",
      HeaderFooterRepetition::kIncremental, 3);
}

TEST_F(PdfAccessibilityTreeHeaderFooterRepetitionTest,
       NotRecordedForSinglePagePdf) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/1u, /*is_tagged=*/false);
  AddPage(0u, "Running Title", "Page 1 of 1");

  // A header and footer are detected, but there is no other page to compare.
  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_GE(page->GetChildCount(), 2u);
  EXPECT_EQ(ax::mojom::Role::kSectionHeader,
            page->GetChildAtIndex(0u)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kSectionFooter,
            page->GetChildAtIndex(page->GetChildCount() - 1)->GetRole());

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.HeaderRepetition", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.FooterRepetition", 0);
}

TEST_F(PdfAccessibilityTreeHeaderFooterRepetitionTest,
       NormalizesDigitsAndWhitespace) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/3u, /*is_tagged=*/false);
  // Headers have static digits and varying internal whitespace, while footers
  // cross a multi-digit boundary and include fullwidth Unicode digits ("１１").
  AddPage(0u, "Copyright 2026", "Page 9");
  AddPage(1u, "Copyright  2026", "Page 10");
  AddPage(2u, "Copyright 2026", "Page \xEF\xBC\x91\xEF\xBC\x91");

  // Exact matches after whitespace collapsing take precedence over digit
  // normalization.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.HeaderRepetition",
      HeaderFooterRepetition::kRepeating, 3);

  // Single-digit, multi-digit, and non-ASCII Unicode digits all normalize to
  // "Page #".
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.FooterRepetition",
      HeaderFooterRepetition::kIncremental, 3);
}

class PdfAccessibilityTreeHeuristicImageMetricsTest
    : public PdfAccessibilityTreeTest {
 protected:
  void SetUp() override {
    PdfAccessibilityTreeTest::SetUp();
    feature_list_.InitWithFeatures(
        {::features::kPdfAccessibilityHeuristicEnhancements},
        {chrome_pdf::features::kPdfTags});
    page_info_.bounds = gfx::Rect(0, 0, 800, 1000);
  }

  static chrome_pdf::AccessibilityImageInfo MakeImage(
      const gfx::RectF& bounds,
      const std::string& alt_text = "") {
    return chrome_pdf::AccessibilityImageInfo(alt_text, /*text_run_index=*/0u,
                                              bounds, /*page_object_index=*/0);
  }

  void AddImageOnlyPage(
      uint32_t page_index,
      const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
    AddImageOnlyPageWithBounds(
        page_index, gfx::Rect(0, page_index * 1000, 800, 1000), images);
  }

  void AddImageOnlyPageWithBounds(
      uint32_t page_index,
      const gfx::Rect& page_bounds,
      const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
    page_info_.page_index = page_index;
    page_info_.bounds = page_bounds;
    page_info_.text_run_count = 0;
    page_info_.char_count = 0;
    page_objects_.images = images;
    for (size_t i = 0; i < page_objects_.images.size(); ++i) {
      page_objects_.images[i].text_run_index = 0;
      page_objects_.images[i].page_object_index = i;
    }
    pdf_accessibility_tree_->SetAccessibilityPageInfo(
        page_info_, /*text_runs=*/{}, /*chars=*/{}, page_objects_);
    WaitForThreadTasks();
  }

  void BuildSinglePage(
      const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
    BuildSinglePageWithStyledText(/*words=*/{}, /*text_bounds=*/{},
                                  /*styles=*/{}, images);
  }

  void BuildSinglePageWithText(
      const std::vector<std::string>& words,
      const std::vector<gfx::RectF>& text_bounds,
      const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
    BuildSinglePageWithStyledText(words, text_bounds, /*styles=*/{}, images);
  }

  void BuildSinglePageWithStyledText(
      const std::vector<std::string>& words,
      const std::vector<gfx::RectF>& text_bounds,
      const std::vector<chrome_pdf::AccessibilityTextStyleInfo>& styles,
      const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
    page_objects_.images = images;
    for (size_t i = 0; i < page_objects_.images.size(); ++i) {
      page_objects_.images[i].text_run_index = words.size();
      page_objects_.images[i].page_object_index = i;
    }
    SetUpUniformHeuristicPage(words, text_bounds, /*directions=*/{}, styles);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       NotRecordedWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);

  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/2u, /*is_tagged=*/false);
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(50.0f, 200.0f, 100.0f, 80.0f))});
  AddImageOnlyPage(1u, {MakeImage(gfx::RectF(50.0f, 200.0f, 100.0f, 80.0f))});

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageCountPerPage", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition", 0);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       SkipsFilteredSubMinDimensionImages) {
  base::HistogramTester histogram_tester;
  BuildSinglePage({
      MakeImage(gfx::RectF(10.0f, 200.0f, 4.0f, 4.0f)),
      MakeImage(gfx::RectF(10.0f, 220.0f, 100.0f, 2.0f)),
      MakeImage(gfx::RectF(10.0f, 240.0f, 3.0f, 3.0f), "Dot"),
      MakeImage(gfx::RectF(100.0f, 300.0f, 80.0f, 80.0f)),
  });

  // The 2 unlabeled sub-5px images are filtered out and not classified.
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kSmallWithAltText, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageCountPerPage", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 2, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       ClassifiesFullPageBackgrounds) {
  base::HistogramTester histogram_tester;
  BuildSinglePage({
      // Covers 80% of page area (640,000 / 800,000).
      MakeImage(gfx::RectF(0.0f, 0.0f, 800.0f, 800.0f)),
      // Narrow sidebar covering 85% of the page height.
      MakeImage(gfx::RectF(0.0f, 0.0f, 100.0f, 850.0f)),
      // Large figure under both limits (80% of the height, 40% of the area).
      MakeImage(gfx::RectF(0.0f, 0.0f, 400.0f, 800.0f)),
  });

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 3);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kFullPageBackground, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest, ClassifiesTextOverlaps) {
  base::HistogramTester histogram_tester;
  chrome_pdf::AccessibilityTextStyleInfo invisible_style = CreateNormalStyle();
  invisible_style.render_mode =
      chrome_pdf::AccessibilityTextRenderMode::kInvisible;
  chrome_pdf::AccessibilityTextStyleInfo visible_style = CreateNormalStyle();
  visible_style.render_mode = chrome_pdf::AccessibilityTextRenderMode::kFill;

  BuildSinglePageWithStyledText(
      {"Invisible OCR", "Visible text", "Caption text"},
      {
          gfx::RectF(150.0f, 250.0f, 100.0f, 20.0f),
          gfx::RectF(150.0f, 450.0f, 100.0f, 20.0f),
          // Caption abutting the bottom edge of the last image (center y=710).
          gfx::RectF(150.0f, 700.0f, 100.0f, 20.0f),
      },
      {invisible_style, visible_style, visible_style},
      {
          MakeImage(gfx::RectF(100.0f, 200.0f, 200.0f, 120.0f)),
          // Thin strip under text still classifies as `kOverlapsText`,
          // since text is checked first.
          MakeImage(gfx::RectF(100.0f, 255.0f, 200.0f, 10.0f)),
          MakeImage(gfx::RectF(100.0f, 400.0f, 200.0f, 120.0f)),
          MakeImage(gfx::RectF(100.0f, 600.0f, 200.0f, 100.0f)),
      });

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 4);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kOverlapsText, 3);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       ClassifiesThinStripsTinyIconsAndMargins) {
  base::HistogramTester histogram_tester;
  BuildSinglePage({
      // Aspect ratio >= 10:1, small and large.
      MakeImage(gfx::RectF(100.0f, 300.0f, 60.0f, 5.0f)),
      MakeImage(gfx::RectF(100.0f, 400.0f, 200.0f, 20.0f)),
      // Narrow but only 5:1, and too long to be an icon.
      MakeImage(gfx::RectF(400.0f, 300.0f, 10.0f, 50.0f)),
      // Tiny icons: max side < 32px, including a narrow 2:1 one.
      MakeImage(gfx::RectF(100.0f, 500.0f, 24.0f, 24.0f)),
      MakeImage(gfx::RectF(200.0f, 500.0f, 10.0f, 20.0f)),
      // Not a tiny icon at exactly 32px.
      MakeImage(gfx::RectF(300.0f, 500.0f, 32.0f, 32.0f)),
      // Fully inside top 10% margin (bottom = 70 <= 100).
      MakeImage(gfx::RectF(50.0f, 20.0f, 100.0f, 50.0f)),
      // Fully inside bottom 10% margin (y = 920 >= 900).
      MakeImage(gfx::RectF(50.0f, 920.0f, 100.0f, 50.0f)),
      // Straddles the top margin boundary (bottom = 130 > 100).
      MakeImage(gfx::RectF(400.0f, 50.0f, 100.0f, 80.0f)),
  });

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 9);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kThinStrip, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kTinyIcon, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kInHeaderOrFooterMargin, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 3);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       IgnoresTextRunsWithEmptyBounds) {
  base::HistogramTester histogram_tester;
  // Whitespace runs have empty bounds, whose center (0, 0) is inside an image
  // at the page's top-left corner.
  BuildSinglePageWithText({" "}, {gfx::RectF()},
                          {MakeImage(gfx::RectF(0.0f, 0.0f, 200.0f, 150.0f))});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       ClassifiesImagesOnOffsetPage) {
  // Image bounds include the page's offset in the document, but text run bounds
  // are relative to the page.
  page_info_.bounds = gfx::Rect(5, 1003, 800, 1000);
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Text"}, {gfx::RectF(150.0f, 450.0f, 100.0f, 20.0f)},
      {
          // Under the text run.
          MakeImage(gfx::RectF(105.0f, 1403.0f, 200.0f, 120.0f)),
          // Inside the top margin.
          MakeImage(gfx::RectF(55.0f, 1023.0f, 100.0f, 50.0f)),
          // Normal figure in the middle of the page.
          MakeImage(gfx::RectF(105.0f, 1603.0f, 200.0f, 100.0f)),
      });

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 3);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kOverlapsText, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kInHeaderOrFooterMargin, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageClassification",
      ImageClassification::kNormalImage, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       PageWithNoImagesRecordsZeroCount) {
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText({"Body text"},
                          {gfx::RectF(50.0f, 200.0f, 200.0f, 20.0f)},
                          /*images=*/{});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageCountPerPage", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageClassification", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 0);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       RecordsTextBelowPercentage) {
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Header", "Body 1", "Body 2", "Footer"},
      {
          // Excluded from body runs (in top 10% margin).
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          // Body run 1 (center y = 310).
          gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
          // Body run 2 (center y = 510).
          gfx::RectF(50.0f, 500.0f, 200.0f, 20.0f),
          // Excluded from body runs (in bottom 10% margin).
          gfx::RectF(50.0f, 950.0f, 100.0f, 12.0f),
      },
      {
          // Above both body runs (bottom = 250) -> 100%.
          MakeImage(gfx::RectF(50.0f, 150.0f, 100.0f, 100.0f)),
          // Between body runs 1 and 2 (bottom = 450) -> 50%.
          MakeImage(gfx::RectF(50.0f, 350.0f, 100.0f, 100.0f)),
          // Below all body runs, above footer (bottom = 700) -> 0%.
          MakeImage(gfx::RectF(50.0f, 600.0f, 100.0f, 100.0f)),
      });

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 3);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 100, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 50, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 0, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       TextBelowPercentageIgnoresRunsWithEmptyBounds) {
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Body", " "},
      {
          gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
          // Empty bounds inside the body, below the image.
          gfx::RectF(50.0f, 600.0f, 0.0f, 0.0f),
      },
      // Below the only non-empty body run (bottom = 450) -> 0%.
      {MakeImage(gfx::RectF(50.0f, 350.0f, 100.0f, 100.0f))});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 0, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       SkipsTextBelowPercentageWhenOnlyHeaderFooterRuns) {
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Header", "Footer"},
      {
          gfx::RectF(50.0f, 20.0f, 100.0f, 12.0f),
          gfx::RectF(50.0f, 950.0f, 100.0f, 12.0f),
      },
      {MakeImage(gfx::RectF(100.0f, 300.0f, 100.0f, 100.0f))});

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 0);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       SkipsTextBelowPercentageForMarginAndFullPageImages) {
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Body 1", "Body 2"},
      {
          gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
          gfx::RectF(50.0f, 500.0f, 200.0f, 20.0f),
      },
      {
          // Inside the top margin.
          MakeImage(gfx::RectF(50.0f, 20.0f, 100.0f, 50.0f)),
          // Inside the bottom margin.
          MakeImage(gfx::RectF(50.0f, 920.0f, 100.0f, 50.0f)),
          // Full-page background.
          MakeImage(gfx::RectF(0.0f, 0.0f, 800.0f, 1000.0f)),
          // Between body runs 1 and 2 (bottom = 450) -> 50%.
          MakeImage(gfx::RectF(400.0f, 350.0f, 100.0f, 100.0f)),
      });

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 50, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       RecordsTextBelowPercentageOnOffsetPage) {
  // Image bounds include the page's offset in the document, but text run bounds
  // are relative to the page.
  page_info_.bounds = gfx::Rect(5, 1003, 800, 1000);
  base::HistogramTester histogram_tester;
  BuildSinglePageWithText(
      {"Body 1", "Body 2"},
      {
          gfx::RectF(50.0f, 300.0f, 200.0f, 20.0f),
          gfx::RectF(50.0f, 500.0f, 200.0f, 20.0f),
      },
      // Between body runs 1 and 2 (page-relative bottom = 450) -> 50%.
      {MakeImage(gfx::RectF(405.0f, 1353.0f, 100.0f, 100.0f))});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageTextBelowPercentage", 50, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       RecordsImageCountPerDocumentOnLastPage) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/3u, /*is_tagged=*/false);
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(50.0f, 200.0f, 100.0f, 80.0f))});
  AddImageOnlyPage(1u, {MakeImage(gfx::RectF(50.0f, 200.0f, 100.0f, 80.0f)),
                        MakeImage(gfx::RectF(250.0f, 200.0f, 100.0f, 80.0f))});
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 0);

  AddImageOnlyPage(2u, /*images=*/{});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 3, 1);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       SkipsDocumentImageMetricsForTaggedPdf) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/2u, /*is_tagged=*/true);
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(50.0f, 20.0f, 100.0f, 40.0f))});
  AddImageOnlyPage(1u, {MakeImage(gfx::RectF(50.0f, 20.0f, 100.0f, 40.0f))});

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageCountPerDocument", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition", 0);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       RecordsImageBoundsRepetitionOnLastPage) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/3u, /*is_tagged=*/false);
  // Image bounds are document-absolute, and page N starts at y = N * 1000.
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(50.0f, 20.0f, 100.0f, 40.0f))});
  // An image at the logo's position but with a different size doesn't match.
  AddImageOnlyPage(1u, {MakeImage(gfx::RectF(100.0f, 1300.0f, 200.0f, 150.0f)),
                        MakeImage(gfx::RectF(50.0f, 1020.0f, 120.0f, 40.0f))});
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition", 0);

  // Logo matching page 0.
  AddImageOnlyPage(2u, {MakeImage(gfx::RectF(50.0f, 2020.0f, 100.0f, 40.0f))});

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition", 4);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition",
      ImageBoundsRepetition::kRepeating, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition",
      ImageBoundsRepetition::kUnique, 2);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       SkipsImageBoundsRepetitionForSinglePagePdf) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/1u, /*is_tagged=*/false);
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(50.0f, 200.0f, 100.0f, 80.0f)),
                        MakeImage(gfx::RectF(250.0f, 200.0f, 100.0f, 80.0f))});

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition", 0);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       MatchesImageBoundsRepetitionAcrossPageOrigins) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/2u, /*is_tagged=*/false);
  // The narrower first page is centered, so the pages start at different x.
  // Both images are at (50, 20) relative to their page.
  AddImageOnlyPageWithBounds(
      0u, gfx::Rect(100, 0, 600, 800),
      {MakeImage(gfx::RectF(150.0f, 20.0f, 100.0f, 40.0f))});
  AddImageOnlyPageWithBounds(
      1u, gfx::Rect(0, 810, 800, 600),
      {MakeImage(gfx::RectF(50.0f, 830.0f, 100.0f, 40.0f))});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition",
      ImageBoundsRepetition::kRepeating, 2);
}

TEST_F(PdfAccessibilityTreeHeuristicImageMetricsTest,
       DuplicateRectsOnSamePageCountAsUnique) {
  base::HistogramTester histogram_tester;
  CreateTreeWithPageCount(/*page_count=*/2u, /*is_tagged=*/false);
  AddImageOnlyPage(0u, {MakeImage(gfx::RectF(100.0f, 200.0f, 80.0f, 60.0f)),
                        MakeImage(gfx::RectF(100.0f, 200.0f, 80.0f, 60.0f))});
  AddImageOnlyPage(1u, /*images=*/{});

  histogram_tester.ExpectUniqueSample(
      "Accessibility.PdfHeuristics.ImageBoundsRepetition",
      ImageBoundsRepetition::kUnique, 2);
}

class PdfAccessibilityTreeStructuredModeTest
    : public PdfAccessibilityTreeTest,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    PdfAccessibilityTreeTest::SetUp();
    if (UseStructuredMode()) {
      pdf_tags_.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
    }
  }

  bool UseStructuredMode() const { return GetParam(); }

  void BuildAndSetAccessibilityTree() {
    page_count_ = 1;
    std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
        CreateAccessibilityDocInfo();

    if (UseStructuredMode()) {
      auto doc_structure_root =
          std::make_unique<chrome_pdf::AccessibilityStructureElement>();
      doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

      auto page_structure =
          std::make_unique<chrome_pdf::AccessibilityStructureElement>();
      page_structure->type = chrome_pdf::PdfTagType::kPart;

      auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
      para->type = chrome_pdf::PdfTagType::kP;
      for (auto& run : text_runs_) {
        para->associated_text_runs_if_available.push_back(&run);
      }

      page_structure->children.push_back(std::move(para));
      doc_structure_root->children.push_back(std::move(page_structure));

      doc_info->is_tagged = true;
      doc_info->structure_tree_root = std::move(doc_structure_root);
    }

    page_info_.text_run_count = text_runs_.size();
    page_info_.char_count = chars_.size();

    pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
    pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                      chars_, page_objects_);

    WaitForThreadTasks();
    WaitForThreadDelayedTasks();
  }

  ui::AXNode* FindFirstStaticTextNode() {
    const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
    if (!pdf_root || pdf_root->GetChildCount() <= 1u) {
      return nullptr;
    }
    const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
    if (!page || page->GetChildCount() == 0u) {
      return nullptr;
    }
    ui::AXNode* static_text = page->GetChildAtIndex(0u);
    while (static_text &&
           static_text->GetRole() != ax::mojom::Role::kStaticText &&
           static_text->GetChildCount() > 0u) {
      static_text = static_text->GetChildAtIndex(0u);
    }
    return static_text;
  }

 private:
  base::test::ScopedFeatureList pdf_tags_;
};

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       TestSelectionConversionViaFindNodeOffset) {
  base::test::ScopedFeatureList pdf_tags;
  if (UseStructuredMode()) {
    pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  }
  CreatePdfAccessibilityTree();

  constexpr size_t kTextRunLength = 6;

  chrome_pdf::AccessibilityTextRunInfo first_run;
  first_run.start_index = 0;
  first_run.len = kTextRunLength;
  first_run.bounds = gfx::RectF(26.0f, 189.0f, 84.0f, 13.0f);
  first_run.direction = chrome_pdf::AccessibilityTextDirection::kNone;
  text_runs_.push_back(first_run);

  // Different location of second and later text run causes a paragraph
  // break for unstructured/heuristic mode.
  chrome_pdf::AccessibilityTextRunInfo second_run;
  second_run.start_index = kTextRunLength;
  second_run.len = kTextRunLength;
  second_run.bounds = gfx::RectF(26.0f, 210.0f, 84.0f, 13.0f);
  second_run.direction = chrome_pdf::AccessibilityTextDirection::kNone;
  text_runs_.push_back(second_run);

  chrome_pdf::AccessibilityTextRunInfo third_run;
  third_run.start_index = kTextRunLength * 2;
  third_run.len = kTextRunLength;
  third_run.bounds = gfx::RectF(26.0f, 210.0f, 84.0f, 13.0f);
  third_run.direction = chrome_pdf::AccessibilityTextDirection::kNone;
  text_runs_.push_back(third_run);

  chrome_pdf::AccessibilityTextRunInfo fourth_run;
  fourth_run.start_index = kTextRunLength * 3;
  fourth_run.len = kTextRunLength;
  fourth_run.bounds = gfx::RectF(26.0f, 210.0f, 84.0f, 13.0f);
  fourth_run.direction = chrome_pdf::AccessibilityTextDirection::kNone;
  text_runs_.push_back(fourth_run);

  chrome_pdf::AccessibilityTextRunInfo fifth_run;
  fifth_run.start_index = kTextRunLength * 4;
  fifth_run.len = kTextRunLength;
  fifth_run.bounds = gfx::RectF(26.0f, 210.0f, 84.0f, 13.0f);
  fifth_run.direction = chrome_pdf::AccessibilityTextDirection::kNone;
  text_runs_.push_back(fifth_run);

  // Create characters: "aaaaaa" for first run
  for (size_t i = 0; i < kTextRunLength; ++i) {
    chars_.push_back({static_cast<uint32_t>('a'), 10});
  }
  // Create characters: "bbbbbb" for second run
  for (size_t i = 0; i < kTextRunLength; ++i) {
    chars_.push_back({static_cast<uint32_t>('b'), 10});
  }
  // Create characters: "cccccc" for third run
  for (size_t i = 0; i < kTextRunLength; ++i) {
    chars_.push_back({static_cast<uint32_t>('c'), 10});
  }
  // Create characters: "dddddd" for fourth run
  for (size_t i = 0; i < kTextRunLength; ++i) {
    chars_.push_back({static_cast<uint32_t>('d'), 10});
  }
  // Create characters: "eeeeee" for fifth run
  for (size_t i = 0; i < kTextRunLength; ++i) {
    chars_.push_back({static_cast<uint32_t>('e'), 10});
  }

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();

  if (UseStructuredMode()) {
    // Build structure tree:
    // Document -> Part -> [Sect -> Sect -> P (first text run), P (second,
    // third, and fourth text run)]
    auto doc_structure_root =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

    auto page_structure =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    page_structure->type = chrome_pdf::PdfTagType::kPart;

    // First element: Sect -> Sect -> P (first text run)
    auto outer_sect =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    outer_sect->type = chrome_pdf::PdfTagType::kSect;

    auto inner_sect =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    inner_sect->type = chrome_pdf::PdfTagType::kSect;

    auto first_para =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    first_para->type = chrome_pdf::PdfTagType::kP;
    first_para->associated_text_runs_if_available.push_back(&text_runs_[0]);

    inner_sect->children.push_back(std::move(first_para));
    outer_sect->children.push_back(std::move(inner_sect));

    // Second element: P (second, third and fourth text runs)
    auto second_para =
        std::make_unique<chrome_pdf::AccessibilityStructureElement>();
    second_para->type = chrome_pdf::PdfTagType::kP;
    second_para->associated_text_runs_if_available.push_back(&text_runs_[1]);
    second_para->associated_text_runs_if_available.push_back(&text_runs_[2]);
    second_para->associated_text_runs_if_available.push_back(&text_runs_[3]);
    second_para->associated_text_runs_if_available.push_back(&text_runs_[4]);

    page_structure->children.push_back(std::move(outer_sect));
    page_structure->children.push_back(std::move(second_para));
    doc_structure_root->children.push_back(std::move(page_structure));

    doc_info->is_tagged = true;
    doc_info->structure_tree_root = std::move(doc_structure_root);
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Get the first StaticText node:
  // If structured: Page -> Section -> Section -> Paragraph -> StaticText
  // If not structured: Page -> Paragraph -> StaticText
  ui::AXNode* static_text = page->GetChildAtIndex(0u);
  while (static_text->GetRole() != ax::mojom::Role::kStaticText &&
         static_text->GetChildAtIndex(0u)) {
    static_text = static_text->GetChildAtIndex(0u);
  }
  ASSERT_NE(nullptr, static_text);

  // Verify that the calculated selection is at the zeroth index of
  // the first node.
  auto tree_data = pdf_accessibility_tree_->tree_data_for_testing();
  EXPECT_EQ(0, tree_data.sel_anchor_offset);
  EXPECT_EQ(0, tree_data.sel_focus_offset);

  // Verify that the selection anchor node ID matches the first StaticText node.
  EXPECT_EQ(static_text->id(), tree_data.sel_anchor_object_id);
  EXPECT_EQ(static_text->id(), tree_data.sel_focus_object_id);

  int32_t out_node_id = -1;
  int32_t out_node_char_index = 0;

  // Now get the node associated with the 10 character.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 10, &out_node_id, &out_node_char_index);

  // Get the last StaticText node:
  // Page -> Paragraph (second child of Page) -> StaticText
  const ui::AXNode* second_static_text =
      page->GetChildAtIndex(1u)->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, second_static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, second_static_text->GetRole());
  EXPECT_EQ(4, out_node_char_index);
  EXPECT_EQ(second_static_text->id(), out_node_id);

  // Get the node and offset associated with the 11 character
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 11, &out_node_id, &out_node_char_index);
  ASSERT_NE(nullptr, second_static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, second_static_text->GetRole());
  EXPECT_EQ(5, out_node_char_index);
  EXPECT_EQ(second_static_text->id(), out_node_id);

  // Get the node and offset associated with the 22 character
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 22, &out_node_id, &out_node_char_index);
  ASSERT_NE(nullptr, second_static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, second_static_text->GetRole());
  EXPECT_EQ(16, out_node_char_index);
  EXPECT_EQ(second_static_text->id(), out_node_id);

  // Get the node and offset associated with the 24 character (end of selection)
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/true, 0, 24, &out_node_id, &out_node_char_index);
  ASSERT_NE(nullptr, second_static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, second_static_text->GetRole());
  EXPECT_EQ(18, out_node_char_index);
  EXPECT_EQ(second_static_text->id(), out_node_id);
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       FindCharacterOffset_MultiLineStaticText) {
  CreatePdfAccessibilityTree();

  // Create two text runs representing two lines in a paragraph.
  // Line 1 ("Jellicle songs ") has 15 chars starting at index 0.
  // Line 2 ("for Jellicle cats") has 17 chars starting at index 15.
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, /*len=*/15, gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  chrome_pdf::AccessibilityTextRunInfo run2 = {
      /*start_index=*/15, /*len=*/17, gfx::RectF(0.0f, 10.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};

  text_runs_ = {run1, run2};

  constexpr std::string_view kText = "Jellicle songs for Jellicle cats";
  for (char c : kText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());

  // Offset 0 (start of Line 1 "Jellicle songs ") -> PDFium char index 0.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 0u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 0));

  // Offset 15 (start of Line 2 "for Jellicle cats") -> PDFium char index 15.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 15u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 15));

  // Offset 16 (second char of Line 2 'o') -> PDFium char index 16.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 16u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 16));
}

TEST_P(PdfAccessibilityTreeStructuredModeTest, SetAndClearBlockHighlight) {
  base::HistogramTester histogram_tester;
  CreatePdfAccessibilityTree();

  // Two text runs representing two lines in a paragraph, as in
  // `FindCharacterOffset_MultiLineStaticText`.
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, /*len=*/15, gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  chrome_pdf::AccessibilityTextRunInfo run2 = {
      /*start_index=*/15, /*len=*/17, gfx::RectF(0.0f, 10.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  text_runs_ = {run1, run2};
  constexpr std::string_view kText = "Jellicle songs for Jellicle cats";
  for (char c : kText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }
  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  ASSERT_EQ(2u, static_text->GetAllChildren().size());
  const ui::AXNode* line2_inline_box = static_text->GetAllChildren()[1];

  // Valid static text node offsets, including end-of-range (`== text length`).
  pdf_accessibility_tree_->SetBlockHighlight(static_text->id(), 16,
                                             static_text->id(), kText.size());
  EXPECT_EQ(std::make_pair(chrome_pdf::PageCharacterIndex{0u, 16u},
                           chrome_pdf::PageCharacterIndex{
                               0u, static_cast<uint32_t>(kText.size())}),
            action_handler_.received_block_highlight());

  // Inline text box node IDs (the fallback path in `FindCharacterOffset()`),
  // including end-of-range.
  action_handler_.reset_received_block_highlight();
  pdf_accessibility_tree_->SetBlockHighlight(line2_inline_box->id(), 2,
                                             line2_inline_box->id(), run2.len);
  EXPECT_EQ(std::make_pair(chrome_pdf::PageCharacterIndex{0u, 17u},
                           chrome_pdf::PageCharacterIndex{
                               0u, static_cast<uint32_t>(kText.size())}),
            action_handler_.received_block_highlight());

  // Out-of-range offsets on static text or inline text box are ignored without
  // wrapping around.
  action_handler_.reset_received_block_highlight();
  pdf_accessibility_tree_->SetBlockHighlight(static_text->id(),
                                             kText.size() + 1,
                                             static_text->id(), kText.size());
  pdf_accessibility_tree_->SetBlockHighlight(
      static_text->id(), 0, static_text->id(),
      std::numeric_limits<uint32_t>::max());
  pdf_accessibility_tree_->SetBlockHighlight(line2_inline_box->id(),
                                             run2.len + 1,
                                             line2_inline_box->id(), run2.len);
  pdf_accessibility_tree_->SetBlockHighlight(
      line2_inline_box->id(), 0, line2_inline_box->id(),
      std::numeric_limits<uint32_t>::max());
  EXPECT_EQ(std::nullopt, action_handler_.received_block_highlight());

  // Non-text node and unknown node IDs are ignored.
  const int32_t root_id = pdf_accessibility_tree_->GetRoot()->id();
  pdf_accessibility_tree_->SetBlockHighlight(root_id, 0, static_text->id(), 1);
  pdf_accessibility_tree_->SetBlockHighlight(static_text->id(), 0, root_id, 0);
  pdf_accessibility_tree_->SetBlockHighlight(/*anchor_node_id=*/999999, 0,
                                             static_text->id(), 1);
  pdf_accessibility_tree_->SetBlockHighlight(static_text->id(), 0,
                                             /*focus_node_id=*/999999, 0);
  EXPECT_EQ(std::nullopt, action_handler_.received_block_highlight());

  // `ClearBlockHighlight()` forwards to the action handler.
  EXPECT_EQ(0, action_handler_.clear_block_highlight_count());
  pdf_accessibility_tree_->ClearBlockHighlight();
  EXPECT_EQ(1, action_handler_.clear_block_highlight_count());

  histogram_tester.ExpectBucketCount(
      "Accessibility.PDF.SetBlockHighlight.Success", true, 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.PDF.SetBlockHighlight.Success", false, 8);
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       FindNodeOffset_MultiLineStaticText) {
  CreatePdfAccessibilityTree();

  // Create two text runs representing two lines in a paragraph.
  // Line 1 ("Jellicle songs ") has 15 chars starting at index 0.
  // Line 2 ("for Jellicle cats") has 17 chars starting at index 15.
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, /*len=*/15, gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  chrome_pdf::AccessibilityTextRunInfo run2 = {
      /*start_index=*/15, /*len=*/17, gfx::RectF(0.0f, 10.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};

  text_runs_ = {run1, run2};

  constexpr std::string_view kText = "Jellicle songs for Jellicle cats";
  for (char c : kText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());

  int32_t out_node_id = -1;
  int32_t out_node_char_index = -1;

  // Offset 0 (start of Line 1 "Jellicle songs ") -> static text char index 0.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 0, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(0, out_node_char_index);

  // Offset 15 (start of Line 2 "for Jellicle cats") -> static text char
  // index 15.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 15, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(15, out_node_char_index);

  // Offset 15 as end of selection (end of Line 1) -> static text char index 15.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/true, 0, 15, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(15, out_node_char_index);

  // Offset 16 (second char of Line 2 'o') -> static text char index 16.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 16, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(16, out_node_char_index);

  // Offset 32 as end of selection (end of Line 2) -> static text char index 32.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/true, 0, 32, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(32, out_node_char_index);
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       FindCharacterOffset_MultiLineStaticTextWithNonAscii) {
  CreatePdfAccessibilityTree();

  // Create two text runs representing two lines in a paragraph.
  // Line 1 contains a multibyte Unicode character (right single quote '’'
  // U+2019). Line 1 ("It’s a cat ") has 11 chars starting at index 0 (13 UTF-8
  // bytes). Line 2 ("named Oliver") has 12 chars starting at index 11.
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, /*len=*/11, gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  chrome_pdf::AccessibilityTextRunInfo run2 = {
      /*start_index=*/11, /*len=*/12, gfx::RectF(0.0f, 10.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};

  text_runs_ = {run1, run2};

  constexpr std::u16string_view kText = u"It’s a cat named Oliver";
  for (char16_t c : kText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());

  // Offset 0 (start of Line 1 "It’s a cat ") -> PDFium char index 0.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 0u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 0));

  // Offset 11 (start of Line 2 "named Oliver") -> PDFium char index 11.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 11u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 11));

  // Offset 12 (second char of Line 2 'a') -> PDFium char index 12.
  EXPECT_EQ((chrome_pdf::PageCharacterIndex{0u, 12u}),
            pdf_accessibility_tree_->FindCharacterOffset(*static_text, 12));
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       FindNodeOffset_MultiLineStaticTextWithNonAscii) {
  CreatePdfAccessibilityTree();

  // Create two text runs representing two lines in a paragraph.
  // Line 1 contains a multibyte Unicode character (right single quote '’'
  // U+2019). Line 1 ("It’s a cat ") has 11 chars starting at index 0 (13 UTF-8
  // bytes). Line 2 ("named Oliver") has 12 chars starting at index 11.
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, /*len=*/11, gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  chrome_pdf::AccessibilityTextRunInfo run2 = {
      /*start_index=*/11, /*len=*/12, gfx::RectF(0.0f, 10.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};

  text_runs_ = {run1, run2};

  constexpr std::u16string_view kText = u"It’s a cat named Oliver";
  for (char16_t c : kText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());

  int32_t out_node_id = -1;
  int32_t out_node_char_index = -1;

  // Offset 0 (start of Line 1 "It’s a cat ") -> static text char index 0.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 0, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(0, out_node_char_index);

  // Offset 11 (start of Line 2 "named Oliver") -> static text char index 11.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 11, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(11, out_node_char_index);

  // Offset 11 as end of selection (end of Line 1) -> static text char index 11.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/true, 0, 11, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(11, out_node_char_index);

  // Offset 12 (second char of Line 2 'a') -> static text char index 12.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/false, 0, 12, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(12, out_node_char_index);

  // Offset 23 as end of selection (end of Line 2) -> static text char index 23.
  pdf_accessibility_tree_->FindNodeOffsetForTesting(
      /*end_of_selection=*/true, 0, 23, &out_node_id, &out_node_char_index);
  EXPECT_EQ(static_text->id(), out_node_id);
  EXPECT_EQ(23, out_node_char_index);
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       CreateInlineTextBoxNode_FiltersControlCharacters) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);

  CreatePdfAccessibilityTree();

  // "Prac\u0002tical Cats\r\n" -> control char \u0002 should be filtered out,
  // trailing \r\n converted to ' '.
  constexpr std::string_view kRawText = "Prac\u0002tical Cats\r\n";
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, static_cast<uint32_t>(kRawText.size()),
      gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  text_runs_ = {run1};

  for (char c : kRawText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(static_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Practical Cats ");
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       CreateInlineTextBoxNode_ReplacesAndCollapsesNewlines) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);

  CreatePdfAccessibilityTree();

  // "Dramatical Cats\r\n\r\n" -> trailing \r\n\r\n converted to ' '.
  constexpr std::string_view kRawText = "Dramatical Cats\r\n\r\n";
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, static_cast<uint32_t>(kRawText.size()),
      gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  text_runs_ = {run1};

  for (char c : kRawText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(static_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Dramatical Cats ");
}

TEST_P(PdfAccessibilityTreeStructuredModeTest,
       CreateInlineTextBoxNode_ReplacesAndCollapsesOtherWhitespace) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPdfAccessibilityHeuristicEnhancements);

  CreatePdfAccessibilityTree();

  // "Pragmatical Cats\t\v\f" -> trailing whitespace converted and collapsed to
  // ' '.
  constexpr std::string_view kRawText = "Pragmatical Cats\t\v\f";
  chrome_pdf::AccessibilityTextRunInfo run1 = {
      /*start_index=*/0, static_cast<uint32_t>(kRawText.size()),
      gfx::RectF(0.0f, 0.0f, 100.0f, 10.0f),
      chrome_pdf::AccessibilityTextDirection::kNone,
      chrome_pdf::AccessibilityTextStyleInfo()};
  text_runs_ = {run1};

  for (char c : kRawText) {
    chars_.push_back({static_cast<uint32_t>(c), 10.0f});
  }

  BuildAndSetAccessibilityTree();

  ui::AXNode* static_text = FindFirstStaticTextNode();
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  EXPECT_EQ(static_text->GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Pragmatical Cats ");
}

INSTANTIATE_TEST_SUITE_P(All,
                         PdfAccessibilityTreeStructuredModeTest,
                         testing::Bool());

TEST_F(PdfAccessibilityTreeTest, StructureTree) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  CreatePdfAccessibilityTree();

  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  text_runs_ = {FirstRunMultiLine(), SecondRunMultiLine(), ThirdRunMultiLine(),
                FourthRunMultiLine()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  para->type = chrome_pdf::PdfTagType::kP;
  para->associated_text_runs_if_available.push_back(&text_runs_[0]);

  // Add image to paragraph to test elements with both text and image.
  auto para_image = std::make_unique<chrome_pdf::AccessibilityImageInfo>();
  para_image->bounds = gfx::RectF(100.0f, 100.0f, 50.0f, 50.0f);
  para_image->alt_text = "Inline image";
  para_image->page_object_index = 0;
  para->associated_image_if_available = std::move(para_image);

  auto article = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  article->type = chrome_pdf::PdfTagType::kArt;
  article->associated_text_runs_if_available.push_back(&text_runs_[1]);

  auto blockquote =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  blockquote->type = chrome_pdf::PdfTagType::kBlockQuote;
  blockquote->associated_text_runs_if_available.push_back(&text_runs_[2]);

  auto heading = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  heading->type = chrome_pdf::PdfTagType::kH1;
  heading->associated_text_runs_if_available.push_back(&text_runs_[3]);

  auto figure = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  figure->type = chrome_pdf::PdfTagType::kFigure;
  figure->alt_text = "Test Figure";

  auto image = std::make_unique<chrome_pdf::AccessibilityImageInfo>();
  image->bounds = gfx::RectF(10.0f, 10.0f, 50.0f, 50.0f);
  image->page_object_index = 0;
  figure->associated_image_if_available = std::move(image);

  // Test empty semantic container with nested child.
  auto section = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  section->type = chrome_pdf::PdfTagType::kSect;

  auto nested_heading =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  nested_heading->type = chrome_pdf::PdfTagType::kH2;
  nested_heading->associated_text_runs_if_available.push_back(&text_runs_[3]);

  section->children.push_back(std::move(nested_heading));

  // Test non-Figure image (e.g., clickable image in Link element).
  auto link = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  link->type = chrome_pdf::PdfTagType::kLink;

  auto link_image = std::make_unique<chrome_pdf::AccessibilityImageInfo>();
  link_image->bounds = gfx::RectF(200.0f, 200.0f, 30.0f, 30.0f);
  link_image->page_object_index = 0;
  link->associated_image_if_available = std::move(link_image);

  page_structure->children.push_back(std::move(para));
  page_structure->children.push_back(std::move(article));
  page_structure->children.push_back(std::move(blockquote));
  page_structure->children.push_back(std::move(heading));
  page_structure->children.push_back(std::move(figure));
  page_structure->children.push_back(std::move(section));
  page_structure->children.push_back(std::move(link));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  EXPECT_FALSE(
      pdf_root->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(7u, page->GetChildCount());

  const ui::AXNode* para_node = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, para_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, para_node->GetRole());

  // Verify paragraph has both text and image children.
  ASSERT_GE(para_node->GetChildCount(), 2u)
      << "Paragraph should have at least 2 children (text and image)";
  bool found_text = false;
  bool found_image = false;
  for (size_t i = 0; i < para_node->GetChildCount(); ++i) {
    const ui::AXNode* child = para_node->GetChildAtIndex(i);
    ASSERT_NE(nullptr, child);
    if (child->GetRole() == ax::mojom::Role::kStaticText) {
      found_text = true;
    } else if (child->GetRole() == ax::mojom::Role::kImage) {
      found_image = true;
      EXPECT_EQ("Inline image",
                child->GetStringAttribute(ax::mojom::StringAttribute::kName));
    }
  }
  EXPECT_TRUE(found_text) << "Text node should be present in paragraph";
  EXPECT_TRUE(found_image) << "Image node should be present in paragraph";

  const ui::AXNode* article_node = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, article_node);
  EXPECT_EQ(ax::mojom::Role::kArticle, article_node->GetRole());

  const ui::AXNode* blockquote_node = page->GetChildAtIndex(2u);
  ASSERT_NE(nullptr, blockquote_node);
  EXPECT_EQ(ax::mojom::Role::kBlockquote, blockquote_node->GetRole());

  const ui::AXNode* heading_node = page->GetChildAtIndex(3u);
  ASSERT_NE(nullptr, heading_node);
  EXPECT_EQ(ax::mojom::Role::kHeading, heading_node->GetRole());

  const ui::AXNode* figure_node = page->GetChildAtIndex(4u);
  ASSERT_NE(nullptr, figure_node);
  EXPECT_EQ(ax::mojom::Role::kFigure, figure_node->GetRole());
  EXPECT_EQ("Test Figure",
            figure_node->GetStringAttribute(ax::mojom::StringAttribute::kName));

  const ui::AXNode* section_node = page->GetChildAtIndex(5u);
  ASSERT_NE(nullptr, section_node);
  EXPECT_EQ(ax::mojom::Role::kSection, section_node->GetRole());
  ASSERT_EQ(1u, section_node->GetChildCount());

  const ui::AXNode* nested_heading_node = section_node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, nested_heading_node);
  EXPECT_EQ(ax::mojom::Role::kHeading, nested_heading_node->GetRole());

  const ui::AXNode* link_node = page->GetChildAtIndex(6u);
  ASSERT_NE(nullptr, link_node);
  EXPECT_EQ(ax::mojom::Role::kImage, link_node->GetRole());
}

TEST_F(PdfAccessibilityTreeTest,
       StructureTreeNoTableDetectionLimitExceededOrTimeMetrics) {
  base::HistogramTester histogram_tester;
  SetUpStyleSplittingTestRunsAndChars();
  page_objects_.segment_limits_exceeded.per_path = true;
  page_objects_.segment_limits_exceeded.per_page = true;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});

  CreatePdfAccessibilityTree();
  ASSERT_TRUE(SetUpAccessibilityTreeForStyleSplitting());

  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.PdfHeuristics.TableDetectionTime", 0);
}

TEST_F(PdfAccessibilityTreeTest, StructureTreeStyleSplittingEnabled) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});

  CreatePdfAccessibilityTree();
  ui::AXNode* paragraph_node = SetUpAccessibilityTreeForStyleSplitting();
  ASSERT_TRUE(paragraph_node);
  // When enabled, style splits create 3 static text nodes.
  ASSERT_EQ(3u, paragraph_node->GetChildCount());

  ui::AXNode* child1 = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child1->GetRole());
  EXPECT_EQ("abcde",
            child1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  ui::AXNode* child2 = paragraph_node->GetChildAtIndex(1);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child2->GetRole());
  EXPECT_EQ("fghij",
            child2->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_TRUE(child2->data().HasTextStyle(ax::mojom::TextStyle::kBold));

  ui::AXNode* child3 = paragraph_node->GetChildAtIndex(2);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child3->GetRole());
  EXPECT_EQ("klmno",
            child3->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, StructureTreeStyleSplittingDisabled) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags},
      {::features::kPdfAccessibilityHeuristicEnhancements});

  CreatePdfAccessibilityTree();
  ui::AXNode* paragraph_node = SetUpAccessibilityTreeForStyleSplitting();
  ASSERT_TRUE(paragraph_node);
  // When disabled, legacy path merges runs into a single static text node.
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* child = paragraph_node->GetChildAtIndex(0);
  EXPECT_EQ(ax::mojom::Role::kStaticText, child->GetRole());
  EXPECT_EQ("abcdefghijklmno",
            child->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

// A tagged heading is split into one static text node per style run, so its
// name has to be stitched back together from all of them.
TEST_F(PdfAccessibilityTreeTest, StructureTreeHeadingIsNamedFromItsContents) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});

  CreatePdfAccessibilityTree();
  ui::AXNode* heading_node = SetUpAccessibilityTreeForStyleSplitting(
      chrome_pdf::PdfTagType::kH1, ax::mojom::Role::kHeading);
  ASSERT_TRUE(heading_node);
  ASSERT_EQ(3u, heading_node->GetChildCount());

  EXPECT_EQ("abcdefghijklmno", heading_node->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));
  EXPECT_EQ(ax::mojom::NameFrom::kContents, heading_node->data().GetNameFrom());
}

// A tagged `Span` becomes an unnamed static text container whose text lives on
// its children, so the heading name must descend into it.
TEST_F(PdfAccessibilityTreeTest, StructureTreeHeadingNameIncludesSpanText) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});

  CreatePdfAccessibilityTree();

  auto span = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  span->type = chrome_pdf::PdfTagType::kSpan;
  span->associated_text_runs_if_available.push_back(&text_runs_[2]);

  auto heading = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  heading->type = chrome_pdf::PdfTagType::kH1;
  heading->associated_text_runs_if_available.push_back(&text_runs_[0]);
  heading->associated_text_runs_if_available.push_back(&text_runs_[1]);
  heading->children.push_back(std::move(span));

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;
  page_structure->children.push_back(std::move(heading));

  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;
  doc_structure_root->children.push_back(std::move(page_structure));

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  const ui::AXNode* heading_node = page->GetChildAtIndex(0u);
  ASSERT_EQ(ax::mojom::Role::kHeading, heading_node->GetRole());

  // Two style-split static text nodes, then the span.
  ASSERT_EQ(3u, heading_node->GetChildCount());
  const ui::AXNode* span_node = heading_node->GetChildAtIndex(2u);
  ASSERT_EQ(ax::mojom::Role::kStaticText, span_node->GetRole());
  EXPECT_FALSE(
      span_node->HasStringAttribute(ax::mojom::StringAttribute::kName));

  EXPECT_EQ("abcdefghijklmno", heading_node->GetStringAttribute(
                                   ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest,
       StructureTreeHeadingUnnamedWhenEnhancementsOff) {
  SetUpStyleSplittingTestRunsAndChars();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags},
      {::features::kPdfAccessibilityHeuristicEnhancements});

  CreatePdfAccessibilityTree();
  ui::AXNode* heading_node = SetUpAccessibilityTreeForStyleSplitting(
      chrome_pdf::PdfTagType::kH1, ax::mojom::Role::kHeading);
  ASSERT_TRUE(heading_node);
  ASSERT_EQ(1u, heading_node->GetChildCount());

  EXPECT_FALSE(
      heading_node->HasStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(PdfAccessibilityTreeTest, StructureTreeAbbreviationExpansion) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  CreatePdfAccessibilityTree();

  text_runs_ = {FirstRunMultiLine(), SecondRunMultiLine(), ThirdRunMultiLine(),
                FourthRunMultiLine()};
  chars_.insert_range(chars_.end(), kDummyCharsData);

  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  // Text element with abbreviation_expansion.
  auto span = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  span->type = chrome_pdf::PdfTagType::kP;
  span->associated_text_runs_if_available.push_back(text_runs_.data());
  span->abbreviation_expansion = "Portable Document Format";

  page_structure->children.push_back(std::move(span));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());

  // abbreviation_expansion maps to kDescription.
  const ui::AXNode* span_node = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, span_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, span_node->GetRole());
  EXPECT_EQ(
      "Portable Document Format",
      span_node->GetStringAttribute(ax::mojom::StringAttribute::kDescription));
}

TEST_F(PdfAccessibilityTreeTest, DocumentLanguageOnRootNode) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  CreatePdfAccessibilityTree();

  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;
  doc_structure_root->language = "en-US";

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  text_runs_ = {FirstRunMultiLine(), SecondRunMultiLine(), ThirdRunMultiLine(),
                FourthRunMultiLine()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  para->type = chrome_pdf::PdfTagType::kP;
  para->associated_text_runs_if_available.push_back(&text_runs_[0]);

  page_structure->children.push_back(std::move(para));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  EXPECT_EQ("en-US", pdf_root->GetStringAttribute(
                         ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest, UntaggedDocumentLanguageOnRootNode) {
  base::test::ScopedFeatureList feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  CreatePdfAccessibilityTree();

  text_runs_ = {FirstTextRun(), SecondTextRun()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));
  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = false;
  doc_info->language = "en-US";

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  EXPECT_EQ("en-US", pdf_root->GetStringAttribute(
                         ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest,
       UntaggedDocumentLanguageOnRootNodeFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  CreatePdfAccessibilityTree();

  text_runs_ = {FirstTextRun(), SecondTextRun()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));
  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = false;
  doc_info->language = "en-US";

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  EXPECT_FALSE(
      pdf_root->HasStringAttribute(ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest,
       DocumentInfoLanguageTakesPrecedenceOverStructureTreeLanguage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {chrome_pdf::features::kPdfTags,
       ::features::kPdfAccessibilityHeuristicEnhancements},
      {});
  CreatePdfAccessibilityTree();

  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;
  doc_structure_root->language = "es";

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  text_runs_ = {FirstRunMultiLine(), SecondRunMultiLine(), ThirdRunMultiLine(),
                FourthRunMultiLine()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  para->type = chrome_pdf::PdfTagType::kP;
  para->associated_text_runs_if_available.push_back(&text_runs_[0]);

  page_structure->children.push_back(std::move(para));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->language = "en-US";
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  EXPECT_EQ("en-US", pdf_root->GetStringAttribute(
                         ax::mojom::StringAttribute::kLanguage));
}

TEST_F(PdfAccessibilityTreeTest, StructureTreeRootAttributes) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  CreatePdfAccessibilityTree();

  // Structure tree:
  //   kDocument -> kPart -> kDocument(lang="es", alt="...") -> kP -> text.
  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  auto pdf_doc = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  pdf_doc->type = chrome_pdf::PdfTagType::kDocument;
  pdf_doc->language = "es";
  pdf_doc->alt_text = "Document description";

  text_runs_ = {FirstTextRun(), SecondTextRun()};
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  auto para = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  para->type = chrome_pdf::PdfTagType::kP;
  para->associated_text_runs_if_available.push_back(&text_runs_[0]);

  pdf_doc->children.push_back(std::move(para));
  page_structure->children.push_back(std::move(pdf_doc));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Tagged PDFs have a /Document element at the root of their structure tree
  // which gets mapped to kGenericContainer to avoid introducing a redundant
  // Document node in the accessibility tree.
  ASSERT_EQ(1u, page->GetChildCount());
  const ui::AXNode* container = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, container);
  EXPECT_EQ(ax::mojom::Role::kGenericContainer, container->GetRole());

  // The container node holds the kDocument attributes.
  EXPECT_EQ("es", container->GetStringAttribute(
                      ax::mojom::StringAttribute::kLanguage));
  EXPECT_EQ(
      "Document description",
      container->GetStringAttribute(ax::mojom::StringAttribute::kDescription));
}

TEST_F(PdfAccessibilityTreeTest, PartiallyTaggedPdfPreservesSemanticStructure) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(chrome_pdf::features::kPdfTags);
  CreatePdfAccessibilityTree();

  // Create 5 text runs.
  // text_run[0]: untagged, at beginning - contains "0000000"
  // text_run[1]: tagged, in first list item - contains "1111111"
  // text_run[2]: untagged, after tagged run - contains "2222222"
  // text_run[3]: tagged, in second list item - contains "3333333"
  // text_run[4]: tagged, in second list item - contains "4444444"
  constexpr size_t kTotalRuns = 5;
  for (size_t i = 0; i < kTotalRuns; ++i) {
    text_runs_.push_back(FirstRunMultiLine());
    text_runs_.back().start_index = i * FirstRunMultiLine().len;
  }
  // Create characters with each text run having its index repeated.
  for (size_t i = 0; i < kTotalRuns * FirstRunMultiLine().len; ++i) {
    char digit = '0' + (i / FirstRunMultiLine().len);
    chars_.push_back({static_cast<uint32_t>(digit), 10});
  }

  // Build structure tree with a list containing 2 list items.
  auto doc_structure_root =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  doc_structure_root->type = chrome_pdf::PdfTagType::kDocument;

  auto page_structure =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  page_structure->type = chrome_pdf::PdfTagType::kPart;

  // Set unassociated text run ranges for text_run[0] and text_run[2].
  page_structure->unassociated_text_run_ranges_for_page.push_back({0, 0});
  page_structure->unassociated_text_run_ranges_for_page.push_back({2, 2});

  auto list = std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  list->type = chrome_pdf::PdfTagType::kL;

  // First list item contains text_run[1].
  auto list_item1 =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  list_item1->type = chrome_pdf::PdfTagType::kLI;
  list_item1->associated_text_runs_if_available.push_back(&text_runs_[1]);

  // Second list item contains text_run[3] and text_run[4].
  auto list_item2 =
      std::make_unique<chrome_pdf::AccessibilityStructureElement>();
  list_item2->type = chrome_pdf::PdfTagType::kLI;
  list_item2->associated_text_runs_if_available.push_back(&text_runs_[3]);
  list_item2->associated_text_runs_if_available.push_back(&text_runs_[4]);

  // text_run[0] and text_run[2] are intentionally not tagged.

  list->children.push_back(std::move(list_item1));
  list->children.push_back(std::move(list_item2));
  page_structure->children.push_back(std::move(list));
  doc_structure_root->children.push_back(std::move(page_structure));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info =
      CreateAccessibilityDocInfo();
  doc_info->is_tagged = true;
  doc_info->structure_tree_root = std::move(doc_structure_root);

  pdf_accessibility_tree_->SetAccessibilityDocInfo(std::move(doc_info));
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);

  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  const ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);

  // Expected structure:
  // Page
  //   - Paragraph (for text_run[0] - untagged)
  //   - List
  //     - ListItem 1 (contains text_run[1] and text_run[2] - untagged)
  //     - ListItem 2 (contains text_run[3] and text_run[4])
  ASSERT_EQ(2u, page->GetChildCount());

  // First child: paragraph containing text_run[0].
  const ui::AXNode* first_para = page->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, first_para);
  EXPECT_EQ(ax::mojom::Role::kParagraph, first_para->GetRole());
  ASSERT_EQ(1u, first_para->GetChildCount());
  const ui::AXNode* first_para_static_text = first_para->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, first_para_static_text->GetRole());
  EXPECT_EQ(1u, first_para_static_text->GetChildCount());

  // Second child: list with 2 list items.
  const ui::AXNode* list_node = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, list_node);
  EXPECT_EQ(ax::mojom::Role::kList, list_node->GetRole());
  ASSERT_EQ(2u, list_node->GetChildCount());

  // First child of list: list item 1 containing text_run[1] and text_run[2].
  const ui::AXNode* list_item1_node = list_node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, list_item1_node);
  EXPECT_EQ(ax::mojom::Role::kListItem, list_item1_node->GetRole());
  ASSERT_EQ(1u, list_item1_node->GetChildCount());
  const ui::AXNode* list_item1_static_text =
      list_item1_node->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, list_item1_static_text->GetRole());
  // List item 1 contains 2 inline text boxes (text_run[1] and text_run[2]).
  EXPECT_EQ(2u, list_item1_static_text->GetChildCount());

  // Second child of list: list item 2 containing text_run[3] and text_run[4].
  const ui::AXNode* list_item2_node = list_node->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, list_item2_node);
  EXPECT_EQ(ax::mojom::Role::kListItem, list_item2_node->GetRole());
  ASSERT_EQ(1u, list_item2_node->GetChildCount());
  const ui::AXNode* list_item2_static_text =
      list_item2_node->GetChildAtIndex(0u);
  EXPECT_EQ(ax::mojom::Role::kStaticText, list_item2_static_text->GetRole());
  // List item 2 contains 2 inline text boxes (text_run[3] and text_run[4]).
  EXPECT_EQ(2u, list_item2_static_text->GetChildCount());

  // Verify total count of inline text boxes equals total runs.
  size_t total_inline_text_box_count = first_para_static_text->GetChildCount() +
                                       list_item1_static_text->GetChildCount() +
                                       list_item2_static_text->GetChildCount();
  EXPECT_EQ(kTotalRuns, total_inline_text_box_count);
}

TEST_F(PdfAccessibilityTreeTest, TestOverlappingAnnots) {
  text_runs_.emplace_back(FirstRunMultiLine());
  text_runs_.emplace_back(SecondRunMultiLine());
  text_runs_.emplace_back(ThirdRunMultiLine());
  text_runs_.emplace_back(FourthRunMultiLine());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f);
    link.url = kChromiumTestUrl;
    link.text_range.index = 0;
    link.text_range.count = 3;
    link.index_in_page = 0;
    page_objects_.links.push_back(std::move(link));
  }

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(1.0f, 2.0f, 5.0f, 6.0f);
    link.url = kChromiumTestUrl;
    link.text_range.index = 1;
    link.text_range.count = 2;
    link.index_in_page = 1;
    page_objects_.links.push_back(std::move(link));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  /*
   * Expected tree structure
   * Document
   * ++ Region
   * ++++ Paragraph
   * ++++++ Link
   * ++++++ Link
   * ++++++ Static Text
   */

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>& child_nodes =
      paragraph_node->GetAllChildren();
  ASSERT_EQ(3u, child_nodes.size());

  ui::AXNode* link_node = child_nodes[0];
  ASSERT_TRUE(link_node);
  EXPECT_EQ(kChromiumTestUrl,
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kUrl));
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  EXPECT_EQ(gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f),
            link_node->data().relative_bounds.bounds);
  ASSERT_EQ(1u, link_node->GetChildCount());

  link_node = child_nodes[1];
  ASSERT_TRUE(link_node);
  EXPECT_EQ(kChromiumTestUrl,
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kUrl));
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  EXPECT_EQ(gfx::RectF(1.0f, 2.0f, 5.0f, 6.0f),
            link_node->data().relative_bounds.bounds);
  ASSERT_EQ(1u, link_node->GetChildCount());

  ui::AXNode* static_text_node = child_nodes[2];
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  ASSERT_EQ(1u, static_text_node->GetChildCount());
}

TEST_F(PdfAccessibilityTreeTest, TestHighlightCreation) {
  constexpr uint32_t kHighlightWhiteColor = MakeARGB(255, 255, 255, 255);
  const char kPopupNoteText[] = "Text Note";

  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityHighlightInfo highlight;
    highlight.bounds = gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f);
    highlight.text_range.index = 0;
    highlight.text_range.count = 2;
    highlight.index_in_page = 0;
    highlight.color = kHighlightWhiteColor;
    highlight.note_text = kPopupNoteText;
    page_objects_.highlights.push_back(std::move(highlight));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  /*
   * Expected tree structure
   * Document
   * ++ Region
   * ++++ Paragraph
   * ++++++ Highlight
   * ++++++++ Static Text
   * ++++++++ Note
   * ++++++++++ Static Text
   */

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* highlight_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(highlight_node);
  EXPECT_EQ(ax::mojom::Role::kPdfActionableHighlight,
            highlight_node->GetRole());
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_AX_ROLE_DESCRIPTION_PDF_HIGHLIGHT),
            highlight_node->GetStringAttribute(
                ax::mojom::StringAttribute::kRoleDescription));
  EXPECT_EQ(gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f),
            highlight_node->data().relative_bounds.bounds);
  ASSERT_TRUE(highlight_node->HasIntAttribute(
      ax::mojom::IntAttribute::kBackgroundColor));
  EXPECT_EQ(kHighlightWhiteColor,
            static_cast<uint32_t>(highlight_node->GetIntAttribute(
                ax::mojom::IntAttribute::kBackgroundColor)));
  ASSERT_EQ(2u, highlight_node->GetChildCount());

  ui::AXNode* static_text_node = highlight_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  ASSERT_EQ(2u, static_text_node->GetChildCount());

  ui::AXNode* popup_note_node = highlight_node->GetChildAtIndex(1);
  ASSERT_TRUE(popup_note_node);
  EXPECT_EQ(ax::mojom::Role::kNote, popup_note_node->GetRole());
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_AX_ROLE_DESCRIPTION_PDF_POPUP_NOTE),
            popup_note_node->GetStringAttribute(
                ax::mojom::StringAttribute::kRoleDescription));
  EXPECT_EQ(gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f),
            popup_note_node->data().relative_bounds.bounds);
  ASSERT_EQ(1u, popup_note_node->GetChildCount());

  ui::AXNode* static_popup_note_text_node = popup_note_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_popup_note_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            static_popup_note_text_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents,
            static_popup_note_text_node->GetNameFrom());
  EXPECT_EQ(kPopupNoteText, static_popup_note_text_node->GetStringAttribute(
                                ax::mojom::StringAttribute::kName));
  EXPECT_EQ(gfx::RectF(1.0f, 1.0f, 5.0f, 6.0f),
            static_popup_note_text_node->data().relative_bounds.bounds);
}

TEST_F(PdfAccessibilityTreeTest, TestPreviousNextOnLine) {
  text_runs_.emplace_back(FirstRunMultiLine());
  text_runs_.emplace_back(SecondRunMultiLine());
  text_runs_.emplace_back(ThirdRunMultiLine());
  text_runs_.emplace_back(FourthRunMultiLine());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    link.url = kChromiumTestUrl;
    link.text_range.index = 2;
    link.text_range.count = 2;
    link.index_in_page = 0;
    page_objects_.links.push_back(std::move(link));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  /*
   * Expected tree structure
   * Document
   * ++ Region
   * ++++ Paragraph
   * ++++++ Static Text
   * ++++++++ Inline Text Box
   * ++++++++ Inline Text Box
   * ++++++ Link
   * ++++++++ Static Text
   * ++++++++++ Inline Text Box
   * ++++++++++ Inline Text Box
   */

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_TRUE(paragraph_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(2u, paragraph_node->GetChildCount());

  ui::AXNode* static_text_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents, static_text_node->GetNameFrom());
  ASSERT_EQ(2u, static_text_node->GetChildCount());

  ui::AXNode* previous_inline_node = static_text_node->GetChildAtIndex(0);
  ASSERT_TRUE(previous_inline_node);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox, previous_inline_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents,
            previous_inline_node->GetNameFrom());
  ASSERT_FALSE(previous_inline_node->HasIntAttribute(
      ax::mojom::IntAttribute::kPreviousOnLineId));

  ui::AXNode* next_inline_node = static_text_node->GetChildAtIndex(1);
  ASSERT_TRUE(next_inline_node);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox, next_inline_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents, next_inline_node->GetNameFrom());
  ASSERT_TRUE(next_inline_node->HasIntAttribute(
      ax::mojom::IntAttribute::kNextOnLineId));

  ASSERT_EQ(next_inline_node->data().id,
            previous_inline_node->GetIntAttribute(
                ax::mojom::IntAttribute::kNextOnLineId));
  ASSERT_EQ(previous_inline_node->data().id,
            next_inline_node->GetIntAttribute(
                ax::mojom::IntAttribute::kPreviousOnLineId));

  ui::AXNode* link_node = paragraph_node->GetChildAtIndex(1);
  ASSERT_TRUE(link_node);
  EXPECT_EQ(kChromiumTestUrl,
            link_node->GetStringAttribute(ax::mojom::StringAttribute::kUrl));
  EXPECT_EQ(ax::mojom::Role::kLink, link_node->GetRole());
  ASSERT_EQ(1u, link_node->GetChildCount());

  static_text_node = link_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents, static_text_node->GetNameFrom());
  ASSERT_EQ(2u, static_text_node->GetChildCount());

  previous_inline_node = static_text_node->GetChildAtIndex(0);
  ASSERT_TRUE(previous_inline_node);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox, previous_inline_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents,
            previous_inline_node->GetNameFrom());
  ASSERT_TRUE(previous_inline_node->HasIntAttribute(
      ax::mojom::IntAttribute::kPreviousOnLineId));
  // Test that text and link on the same line are connected.
  ASSERT_EQ(next_inline_node->data().id,
            previous_inline_node->GetIntAttribute(
                ax::mojom::IntAttribute::kPreviousOnLineId));

  next_inline_node = static_text_node->GetChildAtIndex(1);
  ASSERT_TRUE(next_inline_node);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox, next_inline_node->GetRole());
  EXPECT_EQ(ax::mojom::NameFrom::kContents, next_inline_node->GetNameFrom());
  ASSERT_FALSE(next_inline_node->HasIntAttribute(
      ax::mojom::IntAttribute::kNextOnLineId));

  ASSERT_EQ(next_inline_node->data().id,
            previous_inline_node->GetIntAttribute(
                ax::mojom::IntAttribute::kNextOnLineId));
  ASSERT_EQ(previous_inline_node->data().id,
            next_inline_node->GetIntAttribute(
                ax::mojom::IntAttribute::kPreviousOnLineId));
}

// A line that starts with a link keeps its runs after the link connected on the
// line.
TEST_F(PdfAccessibilityTreeTest, HeuristicPreviousNextOnLineAfterLeadingLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {::features::kPdfAccessibilityHeuristicEnhancements},
      {chrome_pdf::features::kPdfTags});

  chrome_pdf::AccessibilityLinkInfo link;
  link.bounds = gfx::RectF(30.0f, 33.0f, 40.0f, 12.0f);
  link.url = kChromiumTestUrl;
  link.text_range.index = 1;
  link.text_range.count = 1;
  page_objects_.links.push_back(link);

  const ui::AXNode* page =
      SetUpUniformHeuristicPage({"Line one", "Link", ", ", "more text"},
                                {
                                    gfx::RectF(30.0f, 20.0f, 120.0f, 12.0f),
                                    gfx::RectF(30.0f, 33.0f, 40.0f, 12.0f),
                                    gfx::RectF(70.0f, 33.0f, 20.0f, 12.0f),
                                    gfx::RectF(90.0f, 33.0f, 60.0f, 12.0f),
                                });
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(1u, page->GetChildCount());
  const ui::AXNode* paragraph = page->GetChildAtIndex(0u);
  ASSERT_EQ(3u, paragraph->GetChildCount());
  EXPECT_EQ(ax::mojom::Role::kLink, paragraph->GetChildAtIndex(1u)->GetRole());

  const ui::AXNode* static_text = paragraph->GetChildAtIndex(2u);
  ASSERT_EQ(2u, static_text->GetChildCount());
  const ui::AXNode* comma_box = static_text->GetChildAtIndex(0u);
  const ui::AXNode* more_text_box = static_text->GetChildAtIndex(1u);
  EXPECT_EQ(more_text_box->id(),
            comma_box->GetIntAttribute(ax::mojom::IntAttribute::kNextOnLineId));
  EXPECT_EQ(comma_box->id(), more_text_box->GetIntAttribute(
                                 ax::mojom::IntAttribute::kPreviousOnLineId));
}

TEST_F(PdfAccessibilityTreeTest, TextRunsAndCharsMismatch) {
  // `chars_` and `text_runs_` span over the same page text. They should denote
  // the same page text size, but `text_runs_` is incorrect and only denotes 1
  // of 2 text runs.
  text_runs_.emplace_back(FirstTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, UnsortedLinkVector) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    // Add first link in the vector.
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    link.text_range.index = 2;
    link.text_range.count = 0;
    page_objects_.links.push_back(std::move(link));
  }

  {
    // Add second link in the vector.
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    link.text_range.index = 0;
    link.text_range.count = 1;
    page_objects_.links.push_back(std::move(link));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, OutOfBoundLink) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    link.text_range.index = 3;
    link.index_in_page = 0;
    link.text_range.count = 0;
    page_objects_.links.push_back(std::move(link));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, UnsortedImageVector) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    // Add first image to the vector.
    chrome_pdf::AccessibilityImageInfo image;
    image.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    image.text_run_index = 1;
    page_objects_.images.push_back(std::move(image));
  }

  {
    // Add second image to the vector.
    chrome_pdf::AccessibilityImageInfo image;
    image.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    image.text_run_index = 0;
    page_objects_.images.push_back(std::move(image));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, OutOfBoundImage) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityImageInfo image;
    image.bounds = gfx::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    image.text_run_index = 3;
    page_objects_.images.push_back(std::move(image));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, UnsortedHighlightVector) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    // Add first highlight in the vector.
    chrome_pdf::AccessibilityHighlightInfo highlight;
    highlight.bounds = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
    highlight.text_range.index = 2;
    highlight.text_range.count = 0;
    highlight.index_in_page = 0;
    page_objects_.highlights.push_back(std::move(highlight));
  }

  {
    // Add second highlight in the vector.
    chrome_pdf::AccessibilityHighlightInfo highlight;
    highlight.bounds = gfx::RectF(2.0f, 2.0f, 1.0f, 1.0f);
    highlight.text_range.index = 0;
    highlight.text_range.count = 1;
    highlight.index_in_page = 1;
    page_objects_.highlights.push_back(std::move(highlight));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, OutOfBoundHighlight) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityHighlightInfo highlight;
    highlight.bounds = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
    highlight.text_range.index = 3;
    highlight.text_range.count = 0;
    highlight.index_in_page = 0;
    page_objects_.highlights.push_back(std::move(highlight));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  // In case of invalid data, only the initialized data should be in the tree.
  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, UnsortedGraphicVector) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);

  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityFormGraphicInfo graphic;
    graphic.bounds = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
    graphic.text_range.index = 1;
    graphic.text_range.count = 1;
    page_objects_.graphics.push_back(std::move(graphic));
  }

  {
    chrome_pdf::AccessibilityFormGraphicInfo graphic;
    graphic.bounds = gfx::RectF(2.0f, 2.0f, 1.0f, 1.0f);
    graphic.text_range.index = 0;
    graphic.text_range.count = 1;
    page_objects_.graphics.push_back(std::move(graphic));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, OutOfBoundGraphic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);

  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityFormGraphicInfo graphic;
    graphic.bounds = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
    graphic.text_range.index = 2;
    graphic.text_range.count = 1;
    page_objects_.graphics.push_back(std::move(graphic));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  ASSERT_FALSE(pdf_accessibility_tree_->GetRoot());
}

TEST_F(PdfAccessibilityTreeTest, TestActionDataConversion) {
  // This test verifies the AXActionData conversion to
  // `chrome_pdf::AccessibilityActionData`.
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  std::unique_ptr<ui::AXActionTarget> pdf_action_target =
      pdf_accessibility_tree_->CreateActionTarget(root_node->data().id);
  ASSERT_TRUE(pdf_action_target);
  EXPECT_EQ(ui::AXActionTarget::Type::kPdf, pdf_action_target->GetType());
  EXPECT_TRUE(pdf_action_target->ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 50, 50), ax::mojom::ScrollAlignment::kScrollAlignmentLeft,
      ax::mojom::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible));
  chrome_pdf::AccessibilityActionData action_data =
      action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityAction::kScrollToMakeVisible,
            action_data.action);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kLeft,
            action_data.horizontal_scroll_alignment);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kTop,
            action_data.vertical_scroll_alignment);

  EXPECT_TRUE(pdf_action_target->ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 50, 50),
      ax::mojom::ScrollAlignment::kScrollAlignmentRight,
      ax::mojom::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible));
  action_data = action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kRight,
            action_data.horizontal_scroll_alignment);

  EXPECT_TRUE(pdf_action_target->ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 50, 50),
      ax::mojom::ScrollAlignment::kScrollAlignmentBottom,
      ax::mojom::ScrollAlignment::kScrollAlignmentBottom,
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible));
  action_data = action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kBottom,
            action_data.horizontal_scroll_alignment);

  EXPECT_TRUE(pdf_action_target->ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 50, 50),
      ax::mojom::ScrollAlignment::kScrollAlignmentCenter,
      ax::mojom::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible));
  action_data = action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kCenter,
            action_data.horizontal_scroll_alignment);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kClosestToEdge,
            action_data.vertical_scroll_alignment);
  EXPECT_EQ(gfx::Rect({0, 0}, {1, 1}), action_data.target_rect);

  EXPECT_TRUE(pdf_action_target->ScrollToMakeVisible(
      ax::mojom::ScrollAlignment::kScrollAlignmentCenter,
      ax::mojom::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::ScrollBehavior::kDoNotScrollIfVisible));
  action_data = action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityAction::kScrollToMakeVisible,
            action_data.action);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kCenter,
            action_data.horizontal_scroll_alignment);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kTop,
            action_data.vertical_scroll_alignment);
  EXPECT_EQ(gfx::Rect({0, 0}, {1, 1}), action_data.target_rect);
}

TEST_F(PdfAccessibilityTreeTest, TestScrollToGlobalPointDataConversion) {
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  std::unique_ptr<ui::AXActionTarget> pdf_action_target =
      pdf_accessibility_tree_->CreateActionTarget(root_node->data().id);
  ASSERT_TRUE(pdf_action_target);
  EXPECT_EQ(ui::AXActionTarget::Type::kPdf, pdf_action_target->GetType());
  {
    ui::AXActionData action_data;
    action_data.action = ax::mojom::Action::kScrollToPoint;
    action_data.target_point = gfx::Point(50, 50);
    EXPECT_TRUE(pdf_action_target->PerformAction(action_data));
  }

  chrome_pdf::AccessibilityActionData action_data =
      action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityAction::kScrollToGlobalPoint,
            action_data.action);
  EXPECT_EQ(gfx::Point(50, 50), action_data.target_point);
  EXPECT_EQ(gfx::Rect({0, 0}, {1, 1}), action_data.target_rect);
}

TEST_F(PdfAccessibilityTreeTest, TestClickActionDataConversion) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.url = kChromiumTestUrl;
    link.text_range.index = 0;
    link.text_range.count = 1;
    link.bounds = {{0, 0}, {10, 10}};
    link.index_in_page = 0;
    page_objects_.links.push_back(std::move(link));
  }

  {
    chrome_pdf::AccessibilityLinkInfo link;
    link.url = kChromiumTestUrl;
    link.text_range.index = 1;
    link.text_range.count = 1;
    link.bounds = {{10, 10}, {10, 10}};
    link.index_in_page = 1;
    page_objects_.links.push_back(std::move(link));
  }

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_NE(nullptr, page_node);
  ASSERT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());

  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>& para_nodes =
      page_node->GetAllChildren();
  ASSERT_EQ(2u, para_nodes.size());
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>& link_nodes =
      para_nodes[1]->GetAllChildren();
  ASSERT_EQ(1u, link_nodes.size());

  const ui::AXNode* link_node = link_nodes[0];
  std::unique_ptr<ui::AXActionTarget> pdf_action_target =
      pdf_accessibility_tree_->CreateActionTarget(link_node->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_action_target->GetType());
  {
    ui::AXActionData action_data;
    action_data.action = ax::mojom::Action::kDoDefault;
    pdf_action_target->PerformAction(action_data);
  }
  chrome_pdf::AccessibilityActionData pdf_action_data =
      action_handler_.received_action_data();

  EXPECT_EQ(chrome_pdf::AccessibilityAction::kDoDefaultAction,
            pdf_action_data.action);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kNone,
            pdf_action_data.horizontal_scroll_alignment);
  EXPECT_EQ(chrome_pdf::AccessibilityScrollAlignment::kNone,
            pdf_action_data.vertical_scroll_alignment);
  EXPECT_EQ(0u, pdf_action_data.page_index);
  EXPECT_EQ(chrome_pdf::AccessibilityAnnotationType::kLink,
            pdf_action_data.annotation_type);
  EXPECT_EQ(1u, pdf_action_data.annotation_index);
  EXPECT_EQ(gfx::Rect({0, 0}, {0, 0}), pdf_action_data.target_rect);
}

TEST_F(PdfAccessibilityTreeTest, TestEmptyPdfAxActions) {
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  std::unique_ptr<ui::AXActionTarget> pdf_action_target =
      pdf_accessibility_tree_->CreateActionTarget(root_node->data().id);
  ASSERT_TRUE(pdf_action_target);
  gfx::Rect rect = pdf_action_target->GetRelativeBounds();
  EXPECT_TRUE(rect.origin().IsOrigin());
  EXPECT_TRUE(rect.IsEmpty());

  gfx::Point point = pdf_action_target->GetScrollOffset();
  EXPECT_EQ(point.x(), 0);
  EXPECT_EQ(point.y(), 0);

  point = pdf_action_target->MinimumScrollOffset();
  EXPECT_EQ(point.x(), 0);
  EXPECT_EQ(point.y(), 0);

  point = pdf_action_target->MaximumScrollOffset();
  EXPECT_EQ(point.x(), 0);
  EXPECT_EQ(point.y(), 0);
}

TEST_F(PdfAccessibilityTreeTest, TestZoomAndScaleChanges) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  viewport_info_.zoom = 1.0;
  viewport_info_.scale = 1.0;
  viewport_info_.scroll = gfx::Point(0, -56);
  viewport_info_.offset = gfx::Point(57, 0);

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  WaitForThreadTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  ASSERT_EQ(2u, page_node->GetChildCount());
  ui::AXNode* para_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(para_node);
  gfx::RectF rect = para_node->data().relative_bounds.bounds;
  CompareRect({{26.0f, 189.0f}, {84.0f, 13.0f}}, rect);
  gfx::Transform* transform = root_node->data().relative_bounds.transform.get();
  ASSERT_TRUE(transform);
  CompareRect({{83.0f, 245.0f}, {84.0f, 13.0f}}, transform->MapRect(rect));

  float new_device_scale = 1.5f;
  float new_zoom = 1.5f;
  viewport_info_.zoom = new_zoom;
  viewport_info_.scale = new_device_scale;
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  WaitForThreadTasks();

  rect = para_node->data().relative_bounds.bounds;
  transform = root_node->data().relative_bounds.transform.get();
  ASSERT_TRUE(transform);
  CompareRect({{186.75f, 509.25f}, {189.00f, 29.25f}},
              transform->MapRect(rect));
}

TEST_F(PdfAccessibilityTreeTest, TestSelectionActionDataConversion) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));
  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  ASSERT_GT(root_node->GetChildCount(), 1u);
  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_NE(nullptr, page_node);
  ASSERT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>& para_nodes =
      page_node->GetAllChildren();
  ASSERT_EQ(2u, para_nodes.size());
  ASSERT_TRUE(para_nodes[0]);
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>&
      static_text_nodes1 = para_nodes[0]->GetAllChildren();
  ASSERT_EQ(1u, static_text_nodes1.size());
  ASSERT_TRUE(static_text_nodes1[0]);
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>&
      inline_text_nodes1 = static_text_nodes1[0]->GetAllChildren();
  ASSERT_TRUE(inline_text_nodes1[0]);
  ASSERT_EQ(1u, inline_text_nodes1.size());
  ASSERT_TRUE(para_nodes[1]);
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>&
      static_text_nodes2 = para_nodes[1]->GetAllChildren();
  ASSERT_EQ(1u, static_text_nodes2.size());
  ASSERT_TRUE(static_text_nodes2[0]);
  const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>&
      inline_text_nodes2 = static_text_nodes2[0]->GetAllChildren();
  ASSERT_TRUE(inline_text_nodes2[0]);
  ASSERT_EQ(1u, inline_text_nodes2.size());

  std::unique_ptr<ui::AXActionTarget> pdf_anchor_action_target =
      pdf_accessibility_tree_->CreateActionTarget(
          inline_text_nodes1[0]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf,
            pdf_anchor_action_target->GetType());
  std::unique_ptr<ui::AXActionTarget> pdf_focus_action_target =
      pdf_accessibility_tree_->CreateActionTarget(
          inline_text_nodes2[0]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_focus_action_target->GetType());
  EXPECT_TRUE(pdf_anchor_action_target->SetSelection(
      pdf_anchor_action_target.get(), 1, std::nullopt,
      pdf_focus_action_target.get(), 5, std::nullopt));

  chrome_pdf::AccessibilityActionData pdf_action_data =
      action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityAction::kSetSelection,
            pdf_action_data.action);
  EXPECT_EQ(0u, pdf_action_data.selection_start_index.page_index);
  EXPECT_EQ(1u, pdf_action_data.selection_start_index.char_index);
  EXPECT_EQ(0u, pdf_action_data.selection_end_index.page_index);
  EXPECT_EQ(20u, pdf_action_data.selection_end_index.char_index);

  // Verify selection offsets in tree data.
  ui::AXTreeData tree_data;
  pdf_accessibility_tree_->GetTreeData(&tree_data);
  EXPECT_EQ(static_text_nodes1[0]->id(), tree_data.sel_anchor_object_id);
  EXPECT_EQ(0, tree_data.sel_anchor_offset);
  EXPECT_EQ(static_text_nodes1[0]->id(), tree_data.sel_focus_object_id);
  EXPECT_EQ(0, tree_data.sel_focus_offset);

  pdf_anchor_action_target = pdf_accessibility_tree_->CreateActionTarget(
      static_text_nodes1[0]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf,
            pdf_anchor_action_target->GetType());
  pdf_focus_action_target = pdf_accessibility_tree_->CreateActionTarget(
      inline_text_nodes2[0]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_focus_action_target->GetType());
  EXPECT_TRUE(pdf_anchor_action_target->SetSelection(
      pdf_anchor_action_target.get(), 1, std::nullopt,
      pdf_focus_action_target.get(), 4, std::nullopt));

  pdf_action_data = action_handler_.received_action_data();
  EXPECT_EQ(chrome_pdf::AccessibilityAction::kSetSelection,
            pdf_action_data.action);
  EXPECT_EQ(0u, pdf_action_data.selection_start_index.page_index);
  EXPECT_EQ(1u, pdf_action_data.selection_start_index.char_index);
  EXPECT_EQ(0u, pdf_action_data.selection_end_index.page_index);
  EXPECT_EQ(19u, pdf_action_data.selection_end_index.char_index);

  pdf_anchor_action_target =
      pdf_accessibility_tree_->CreateActionTarget(para_nodes[0]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf,
            pdf_anchor_action_target->GetType());
  pdf_focus_action_target =
      pdf_accessibility_tree_->CreateActionTarget(para_nodes[1]->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_focus_action_target->GetType());
  EXPECT_FALSE(pdf_anchor_action_target->SetSelection(
      pdf_anchor_action_target.get(), 1, std::nullopt,
      pdf_focus_action_target.get(), 5, std::nullopt));
}

TEST_F(PdfAccessibilityTreeTest, TestShowContextMenuAction) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();

  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_TRUE(root_node);

  std::unique_ptr<ui::AXActionTarget> pdf_action_target =
      pdf_accessibility_tree_->CreateActionTarget(root_node->data().id);
  ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_action_target->GetType());
  {
    ui::AXActionData action_data;
    action_data.action = ax::mojom::Action::kShowContextMenu;

    // This PDF accessibility tree is attached to a body element.
    EXPECT_TRUE(pdf_action_target->PerformAction(action_data));
  }
}

TEST_F(PdfAccessibilityTreeTest, StitchChildTreeAction) {
  CreatePdfAccessibilityTree();
  text_runs_ = {FirstTextRun(), SecondTextRun()};
  chars_ = {std::begin(kDummyCharsData), std::end(kDummyCharsData)};
  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();
  chrome_pdf::AccessibilityImageInfo fake_image = CreateMockInaccessibleImage();
  fake_image.text_run_index = 1u;
  fake_image.page_object_index = 0u;
  page_objects_.images.push_back(fake_image);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);

  ui::AXNode fake_root(&pdf_accessibility_tree_->tree_for_testing(),
                       /*parent=*/nullptr,
                       /*id=*/1,
                       /*index_in_parent=*/0u);
  auto child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kStitchChildTree;
  action_data.target_tree_id =
      pdf_accessibility_tree_->tree_for_testing().data().tree_id;
  action_data.target_node_id = fake_root.id();
  action_data.child_tree_id = child_tree_id;
  {
    std::unique_ptr<ui::AXActionTarget> pdf_action_target =
        pdf_accessibility_tree_->CreateActionTarget(fake_root.id());

    // This is a fake node, so no action was created.
    ASSERT_EQ(ui::AXActionTarget::Type::kNull, pdf_action_target->GetType());
    ASSERT_EQ(nullptr, pdf_accessibility_tree_->GetRoot());
    EXPECT_FALSE(pdf_action_target->PerformAction(action_data))
        << "PDF must first be fully loaded.";
  }

  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  ui::AXNode* pdf_root = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(pdf_root, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(pdf_root->GetChildCount(), 1u);
  ui::AXNode* page = pdf_root->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page);
  ASSERT_EQ(2u, page->GetChildCount());

  ui::AXNode* paragraph = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(2u, paragraph->GetChildCount());

  ui::AXNode* image = paragraph->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, image);
  ASSERT_EQ(ax::mojom::Role::kImage, image->GetRole());

  std::unique_ptr<ui::AXTreeManager> child_tree_manager;
  {
    //
    // Set up a child tree that will be stitched into the PDF making the above
    // `image` invisible.
    //

    ui::AXNodeData root;
    root.id = 1;
    ui::AXNodeData button;
    button.id = 2;
    ui::AXNodeData static_text;
    static_text.id = 3;
    ui::AXNodeData inline_box;
    inline_box.id = 4;

    root.role = ax::mojom::Role::kRootWebArea;
    root.AddBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject,
                          true);
    root.child_ids = {button.id};

    button.role = ax::mojom::Role::kButton;
    button.AddBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject,
                            true);
    button.SetName("Button");
    // Name is not visible in the tree's text representation, i.e. it may be
    // coming from an aria-label.
    button.SetNameFrom(ax::mojom::NameFrom::kAttribute);
    button.relative_bounds.bounds = gfx::RectF(20, 20, 200, 30);
    button.child_ids = {static_text.id};

    static_text.role = ax::mojom::Role::kStaticText;
    static_text.SetName("Button's visible text");
    static_text.child_ids = {inline_box.id};

    inline_box.role = ax::mojom::Role::kInlineTextBox;
    inline_box.SetName("Button's visible text");

    ui::AXTreeUpdate update;
    update.root_id = root.id;
    update.nodes = {root, button, static_text, inline_box};
    update.has_tree_data = true;
    update.tree_data.tree_id = child_tree_id;
    update.tree_data.parent_tree_id =
        pdf_accessibility_tree_->tree_for_testing().GetAXTreeID();
    update.tree_data.title = "Generated content";

    auto child_tree = std::make_unique<ui::AXTree>(update);
    child_tree_manager =
        std::make_unique<ui::AXTreeManager>(std::move(child_tree));
  }

  action_data.target_node_id = paragraph->id();
  {
    std::unique_ptr<ui::AXActionTarget> pdf_action_target =
        pdf_accessibility_tree_->CreateActionTarget(paragraph->data().id);
    ASSERT_EQ(ui::AXActionTarget::Type::kPdf, pdf_action_target->GetType());
    EXPECT_TRUE(pdf_action_target->PerformAction(action_data));
  }

  // Fetch `paragraph` again since its pointer would have been invalidated.
  paragraph = page->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(ax::mojom::Role::kParagraph, paragraph->GetRole());
  EXPECT_EQ(child_tree_id.ToString(),
            paragraph->data().GetStringAttribute(
                ax::mojom::StringAttribute::kChildTreeId));
  EXPECT_EQ(1u, paragraph->GetChildCountCrossingTreeBoundary());

  const ui::AXNode* child_root =
      paragraph->GetChildAtIndexCrossingTreeBoundary(0u);
  ASSERT_NE(nullptr, child_root);
  EXPECT_EQ(ax::mojom::Role::kRootWebArea, child_root->GetRole());
  const ui::AXNode* button = child_root->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, button);
  EXPECT_EQ(ax::mojom::Role::kButton, button->GetRole());
  const ui::AXNode* static_text = button->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, static_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text->GetRole());
  const ui::AXNode* inline_box = static_text->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, inline_box);
  EXPECT_EQ(ax::mojom::Role::kInlineTextBox, inline_box->GetRole());
  EXPECT_EQ(0u, inline_box->GetChildCount());
}

TEST_F(PdfAccessibilityTreeTest, GetImageInfo) {
  CreatePdfAccessibilityTree();

  // Page 0 with two images at non-zero page object indices, and page 1 with
  // one image.
  SetUpPagesWithImages(
      {{chrome_pdf::AccessibilityImageInfo(
            /*alt_text=*/"Image 1", /*text_run_index=*/0u,
            gfx::RectF(10.0f, 10.0f, 50.0f, 50.0f), /*page_object_index=*/3),
        chrome_pdf::AccessibilityImageInfo(
            /*alt_text=*/"Image 2", /*text_run_index=*/0u,
            gfx::RectF(10.0f, 70.0f, 50.0f, 50.0f), /*page_object_index=*/7)},
       {chrome_pdf::AccessibilityImageInfo(
           /*alt_text=*/"Image 3", /*text_run_index=*/0u,
           gfx::RectF(20.0f, 20.0f, 40.0f, 40.0f), /*page_object_index=*/5)}});

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false, /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
  ASSERT_EQ(3u, root_node->GetChildCount());

  const ui::AXNode* page0_image0 =
      GetImageNode(root_node, /*page_index=*/0u, /*image_index=*/0u);
  const ui::AXNode* page0_image1 =
      GetImageNode(root_node, /*page_index=*/0u, /*image_index=*/1u);
  const ui::AXNode* page1_image0 =
      GetImageNode(root_node, /*page_index=*/1u, /*image_index=*/0u);
  ASSERT_NE(nullptr, page0_image0);
  ASSERT_NE(nullptr, page0_image1);
  ASSERT_NE(nullptr, page1_image0);
  EXPECT_EQ(ax::mojom::Role::kImage, page0_image0->GetRole());
  EXPECT_EQ(ax::mojom::Role::kImage, page0_image1->GetRole());
  EXPECT_EQ(ax::mojom::Role::kImage, page1_image0->GetRole());

  const int32_t page0_image0_id = page0_image0->id();
  const int32_t page0_image1_id = page0_image1->id();
  const int32_t page1_image0_id = page1_image0->id();

  EXPECT_EQ((PdfAccessibilityTree::ImageInfo{0u, 3}),
            pdf_accessibility_tree_->GetImageInfo(page0_image0_id));
  EXPECT_EQ((PdfAccessibilityTree::ImageInfo{0u, 7}),
            pdf_accessibility_tree_->GetImageInfo(page0_image1_id));
  EXPECT_EQ((PdfAccessibilityTree::ImageInfo{1u, 5}),
            pdf_accessibility_tree_->GetImageInfo(page1_image0_id));

  // Non-image nodes and unknown IDs should return std::nullopt.
  const ui::AXNode* page0_node = root_node->GetChildAtIndex(1u);
  ASSERT_NE(nullptr, page0_node);
  const ui::AXNode* para0_node = page0_node->GetChildAtIndex(0u);
  ASSERT_NE(nullptr, para0_node);
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(root_node->id()));
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(page0_node->id()));
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(para0_node->id()));
  EXPECT_EQ(std::nullopt, pdf_accessibility_tree_->GetImageInfo(0));

  // Reloading the accessibility tree should clear previous image mappings.
  SetUpPagesWithImages({{}});

  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(page0_image0_id));
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(page0_image1_id));
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(page1_image0_id));

  // Receiving invalid plugin data on a subsequent page destroys the tree and
  // clears previous image mappings.
  page_count_ = 2u;
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());

  chrome_pdf::AccessibilityImageInfo valid_image;
  valid_image.alt_text = "Valid image";
  valid_image.bounds = gfx::RectF(0.0f, 0.0f, 10.0f, 10.0f);
  valid_image.text_run_index = 0;
  valid_image.page_object_index = 9;
  page_objects_.images = {valid_image};
  page_info_.page_index = 0u;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  const ui::AXNode* valid_image_node =
      GetImageNode(pdf_accessibility_tree_->GetRoot(), /*page_index=*/0u,
                   /*image_index=*/0u);
  ASSERT_NE(nullptr, valid_image_node);
  const int32_t valid_image_node_id = valid_image_node->id();
  EXPECT_EQ((PdfAccessibilityTree::ImageInfo{0u, 9}),
            pdf_accessibility_tree_->GetImageInfo(valid_image_node_id));

  chrome_pdf::AccessibilityImageInfo invalid_image;
  invalid_image.text_run_index = 99;
  page_objects_.images = {invalid_image};
  page_info_.page_index = 1u;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  WaitForThreadDelayedTasks();

  EXPECT_EQ(nullptr, pdf_accessibility_tree_->GetRoot());
  EXPECT_EQ(std::nullopt,
            pdf_accessibility_tree_->GetImageInfo(valid_image_node_id));
}

TEST_F(PdfAccessibilityTreeTest, GetImageForNode) {
  CreatePdfAccessibilityTree();

  SetUpPagesWithImages({{chrome_pdf::AccessibilityImageInfo(
      /*alt_text=*/"Image 1", /*text_run_index=*/0u,
      gfx::RectF(0.0f, 0.0f, 10.0f, 10.0f), /*page_object_index=*/5)}});

  const ui::AXNode* image_node =
      GetImageNode(pdf_accessibility_tree_->GetRoot(), /*page_index=*/0u,
                   /*image_index=*/0u);
  ASSERT_NE(nullptr, image_node);
  EXPECT_EQ(ax::mojom::Role::kImage, image_node->GetRole());

  SkBitmap expected_bitmap;
  expected_bitmap.allocN32Pixels(24, 36);
  image_fetcher_.set_image_bitmap(expected_bitmap);

  // Unknown node ID returns an empty bitmap without querying `image_fetcher_`.
  {
    base::test::TestFuture<const SkBitmap&> future;
    pdf_accessibility_tree_->GetImageForNode(/*ax_node_id=*/999,
                                             future.GetCallback());
    EXPECT_TRUE(future.Get().drawsNothing());
    EXPECT_EQ(std::nullopt, image_fetcher_.received_image_info());
    EXPECT_EQ(std::nullopt, image_fetcher_.received_max_image_dimension());
  }

  // Valid image node ID resolves to (`page_index`=0, `page_object_index`=5)
  // and returns the bitmap from `image_fetcher_`.
  {
    base::test::TestFuture<const SkBitmap&> future;
    pdf_accessibility_tree_->GetImageForNode(image_node->id(),
                                             future.GetCallback());
    const SkBitmap& result = future.Get();
    EXPECT_FALSE(result.drawsNothing());
    EXPECT_EQ(24, result.width());
    EXPECT_EQ(36, result.height());
    EXPECT_EQ((PdfAccessibilityTree::ImageInfo{0u, 5}),
              image_fetcher_.received_image_info());
    EXPECT_EQ(4096u, image_fetcher_.received_max_image_dimension());
  }
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
class PdfOcrTest : public PdfAccessibilityTreeTest {
 protected:
  void SendViewportAndDocInfo() {
    pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
    pdf_accessibility_tree_->SetAccessibilityDocInfo(
        CreateAccessibilityDocInfo());
  }

  // Sets up page `page_index` with two text runs and an image.
  void SetUpTextAndImagePage(uint32_t page_index) {
    ResetPageData(page_index);
    text_runs_.emplace_back(FirstTextRun());
    text_runs_.emplace_back(SecondTextRun());
    chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                  std::end(kDummyCharsData));
    page_objects_.images.push_back(
        CreateMockImage(/*text_run_index=*/text_runs_.size()));
    page_info_.text_run_count = text_runs_.size();
    page_info_.char_count = chars_.size();
  }

  // Sets up page `page_index` with an image and no text.
  void SetUpImageOnlyPage(uint32_t page_index) {
    ResetPageData(page_index);
    page_objects_.images.push_back(CreateMockImage(/*text_run_index=*/0));
  }

  void SendPage() {
    pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                      chars_, page_objects_);
  }

  const ui::AXNode* GetStatusNode() const {
    const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
    if (!root_node) {
      return nullptr;
    }
    const ui::AXNode* status_wrapper_node = root_node->GetChildAtIndex(0);
    if (!status_wrapper_node) {
      return nullptr;
    }
    return status_wrapper_node->GetChildAtIndex(0);
  }

  // Checks that `page_node` is a page with the content from
  // `SetUpTextAndImagePage()` or, if `expect_text` is false,
  // `SetUpImageOnlyPage()`.
  static void CheckPageNode(const ui::AXNode* page_node, bool expect_text) {
    ASSERT_TRUE(page_node);
    EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
    EXPECT_EQ(expect_text,
              SubtreeHasRole(page_node, ax::mojom::Role::kStaticText));
    EXPECT_TRUE(SubtreeHasRole(page_node, ax::mojom::Role::kImage));
  }

 private:
  void ResetPageData(uint32_t page_index) {
    text_runs_.clear();
    chars_.clear();
    page_objects_ = chrome_pdf::AccessibilityPageObjects();
    page_info_.page_index = page_index;
    page_info_.text_run_count = 0;
    page_info_.char_count = 0;
    page_info_.is_searchified = false;
  }

  // Unlike `CreateMockInaccessibleImage()`, the image is large enough not to
  // be filtered out as decorative by the heuristic enhancements (< 5x5).
  chrome_pdf::AccessibilityImageInfo CreateMockImage(uint32_t text_run_index) {
    chrome_pdf::AccessibilityImageInfo image = CreateMockInaccessibleImage();
    image.bounds = gfx::RectF(0.0f, 0.0f, 10.0f, 10.0f);
    image.text_run_index = text_run_index;
    return image;
  }

  static bool SubtreeHasRole(const ui::AXNode* node, ax::mojom::Role role) {
    if (node->GetRole() == role) {
      return true;
    }
    for (const ui::AXNode* child : node->children()) {
      if (SubtreeHasRole(child, role)) {
        return true;
      }
    }
    return false;
  }
};

TEST_F(PdfOcrTest, CheckLiveRegionPoliteStatus) {
  CreatePdfAccessibilityTree();

  page_objects_.images.push_back(CreateMockInaccessibleImage());

  // Get and use the underlying AXTree to create an AXEventGenerator. This
  // event generator is usually instrumented in the test.
  ui::AXTree& tree = pdf_accessibility_tree_->tree_for_testing();
  ui::AXEventGenerator event_generator(&tree);
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  WaitForThreadTasks();

  ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_NE(nullptr, root_node);
  EXPECT_EQ(ax::mojom::Role::kPdfRoot, root_node->GetRole());
  ASSERT_EQ(1u, root_node->GetChildCount());

  ui::AXNode* status_wrapper_node = root_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_wrapper_node);
  EXPECT_EQ(ax::mojom::Role::kBanner, status_wrapper_node->GetRole());
  ASSERT_EQ(1u, status_wrapper_node->GetChildCount());

  ui::AXNode* status_node = status_wrapper_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_node);
  EXPECT_EQ(ax::mojom::Role::kStatus, status_node->GetRole());
  EXPECT_EQ(1u, status_node->GetChildCount());
  EXPECT_TRUE(
      status_node->GetBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic));
  constexpr char kDefaultLiveRegionRelevant[] = "additions text";
  EXPECT_EQ(kDefaultLiveRegionRelevant,
            status_node->GetStringAttribute(
                ax::mojom::StringAttribute::kLiveRelevant));
  constexpr char kStatusLiveRegion[] = "polite";
  EXPECT_EQ(kStatusLiveRegion, status_node->GetStringAttribute(
                                   ax::mojom::StringAttribute::kLiveStatus));
  EXPECT_TRUE(status_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kContainerLiveAtomic));
  EXPECT_EQ(kDefaultLiveRegionRelevant,
            status_node->GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveRelevant));
  EXPECT_EQ(kStatusLiveRegion,
            status_node->GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus));

  EXPECT_THAT(
      event_generator,
      UnorderedElementsAre(
          HasEventAtNode(ui::AXEventGenerator::Event::SUBTREE_CREATED,
                         root_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::LIVE_REGION_CREATED,
                         status_node->id())));

  page_info_.page_index = 0;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  uint32_t pages_plus_status_node_count = page_count_ + 1u;
  ASSERT_EQ(pages_plus_status_node_count, root_node->GetChildCount());

  ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_NE(nullptr, page_node);
  ASSERT_EQ(1u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, paragraph_node);
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* image_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, image_node);

  EXPECT_THAT(
      event_generator,
      UnorderedElementsAre(
          HasEventAtNode(ui::AXEventGenerator::Event::SUBTREE_CREATED,
                         root_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::CHILDREN_CHANGED,
                         root_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::LIVE_REGION_CREATED,
                         status_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::LIVE_REGION_NODE_CHANGED,
                         status_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::NAME_CHANGED,
                         status_node->id()),
          HasEventAtNode(ui::AXEventGenerator::Event::NAME_CHANGED,
                         status_node->data().child_ids[0])));
}

TEST_F(PdfOcrTest, CheckLiveRegionNotSetWhenInBackground) {
  CreatePdfAccessibilityTree();
  // Simulate going to the background.
  pdf_accessibility_tree_->WasHidden();

  page_objects_.images.push_back(CreateMockInaccessibleImage());
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  WaitForThreadTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_NE(nullptr, root_node);
  EXPECT_EQ(ax::mojom::Role::kPdfRoot, root_node->GetRole());
  ASSERT_EQ(1u, root_node->GetChildCount());

  const ui::AXNode* status_wrapper_node = root_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_wrapper_node);
  EXPECT_EQ(ax::mojom::Role::kBanner, status_wrapper_node->GetRole());
  ASSERT_EQ(1u, status_wrapper_node->GetChildCount());

  const ui::AXNode* status_node = status_wrapper_node->GetChildAtIndex(0);
  ASSERT_NE(nullptr, status_node);
  EXPECT_EQ(ax::mojom::Role::kStatus, status_node->GetRole());
  EXPECT_EQ(1u, status_node->GetChildCount());
  EXPECT_FALSE(
      status_node->HasBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic));
  EXPECT_FALSE(status_node->HasStringAttribute(
      ax::mojom::StringAttribute::kLiveRelevant));
  EXPECT_FALSE(
      status_node->HasStringAttribute(ax::mojom::StringAttribute::kLiveStatus));
  EXPECT_FALSE(status_node->HasBoolAttribute(
      ax::mojom::BoolAttribute::kContainerLiveAtomic));
  EXPECT_FALSE(status_node->HasStringAttribute(
      ax::mojom::StringAttribute::kContainerLiveRelevant));
  EXPECT_FALSE(status_node->HasStringAttribute(
      ax::mojom::StringAttribute::kContainerLiveStatus));
}

TEST_F(PdfOcrTest, FeatureNotificationOnInaccessiblePdf) {
  CreatePdfAccessibilityTree();

  page_objects_.images.push_back(CreateMockInaccessibleImage());

  // Get and use the underlying AXTree to create an AXEventGenerator. This
  // event generator is usually instrumented in the test.
  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  WaitForThreadTasks();

  page_info_.page_index = 0;
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/true,
                          /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);
}

TEST_F(PdfOcrTest, NoFeatureNotificationOnAccessiblePdf) {
  text_runs_.emplace_back(FirstTextRun());
  text_runs_.emplace_back(SecondTextRun());
  chars_.insert(chars_.end(), std::begin(kDummyCharsData),
                std::end(kDummyCharsData));

  page_info_.text_run_count = text_runs_.size();
  page_info_.char_count = chars_.size();
  CreatePdfAccessibilityTree();

  pdf_accessibility_tree_->SetAccessibilityViewportInfo(viewport_info_);
  pdf_accessibility_tree_->SetAccessibilityDocInfo(
      CreateAccessibilityDocInfo());
  pdf_accessibility_tree_->SetAccessibilityPageInfo(page_info_, text_runs_,
                                                    chars_, page_objects_);
  WaitForThreadTasks();
  // Wait for `PdfAccessibilityTree::UnserializeNodes()`, a delayed task.
  WaitForThreadDelayedTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  // `is_pdf_ocr_test` needs to be set to false below, as it shouldn't announce
  // the PDF OCR feature notification in this case.
  CheckRootAndStatusNodes(root_node, page_count_,
                          /*is_pdf_ocr_test=*/false,
                          /*is_ocr_completed=*/false,
                          /*create_empty_ocr_results=*/false);

  ASSERT_GT(root_node->GetChildCount(), 1u);
  const ui::AXNode* page_node = root_node->GetChildAtIndex(1);
  ASSERT_TRUE(page_node);
  EXPECT_EQ(ax::mojom::Role::kRegion, page_node->GetRole());
  ASSERT_EQ(2u, page_node->GetChildCount());

  ui::AXNode* paragraph_node = page_node->GetChildAtIndex(0);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_TRUE(paragraph_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  ui::AXNode* static_text_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  ASSERT_EQ(1u, static_text_node->GetChildCount());

  paragraph_node = page_node->GetChildAtIndex(1);
  ASSERT_TRUE(paragraph_node);
  EXPECT_EQ(ax::mojom::Role::kParagraph, paragraph_node->GetRole());
  EXPECT_TRUE(paragraph_node->GetBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject));
  ASSERT_EQ(1u, paragraph_node->GetChildCount());

  static_text_node = paragraph_node->GetChildAtIndex(0);
  ASSERT_TRUE(static_text_node);
  EXPECT_EQ(ax::mojom::Role::kStaticText, static_text_node->GetRole());
  ASSERT_EQ(1u, static_text_node->GetChildCount());
}

// Pages with text are never searchified, so an image on a page with text must
// not trigger the PDF OCR feature notification.
TEST_F(PdfOcrTest, NoFeatureNotificationOnAccessiblePdfWithImage) {
  CreatePdfAccessibilityTree();
  SendViewportAndDocInfo();
  SetUpTextAndImagePage(/*page_index=*/0);
  SendPage();
  WaitForThreadTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_TRUE(root_node);
  ASSERT_NO_FATAL_FAILURE(
      CheckRootAndStatusNodes(root_node, page_count_,
                              /*is_pdf_ocr_test=*/false,
                              /*is_ocr_completed=*/false,
                              /*create_empty_ocr_results=*/false));
  ASSERT_NO_FATAL_FAILURE(
      CheckPageNode(root_node->GetChildAtIndex(1), /*expect_text=*/true));

  const ui::AXNode* status_node = GetStatusNode();
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PDF_LOADED_TO_A11Y_TREE),
            status_node->GetStringAttribute(ax::mojom::StringAttribute::kName));

  // Wait for the delayed `PdfAccessibilityTree::ResetStatusNodeAttributes()`
  // task to clear the "loaded" status message.
  WaitForThreadDelayedTasks();
  EXPECT_FALSE(
      status_node->HasStringAttribute(ax::mojom::StringAttribute::kName));
}

// A page with images and no text would have been searchified, so the
// notification is still expected when another page has text. The image-only
// page comes first, so a later page cannot reset the result.
TEST_F(PdfOcrTest, FeatureNotificationOnPartiallyInaccessiblePdf) {
  page_count_ = 2;
  CreatePdfAccessibilityTree();
  SendViewportAndDocInfo();
  SetUpImageOnlyPage(/*page_index=*/0);
  SendPage();
  SetUpTextAndImagePage(/*page_index=*/1);
  SendPage();
  WaitForThreadTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_TRUE(root_node);
  ASSERT_NO_FATAL_FAILURE(
      CheckPageNode(root_node->GetChildAtIndex(1), /*expect_text=*/false));
  ASSERT_NO_FATAL_FAILURE(
      CheckPageNode(root_node->GetChildAtIndex(2), /*expect_text=*/true));

  // Advance past the status-reset delay to verify the OCR alert stays set.
  WaitForThreadDelayedTasks();
  ASSERT_NO_FATAL_FAILURE(
      CheckRootAndStatusNodes(root_node, page_count_,
                              /*is_pdf_ocr_test=*/true,
                              /*is_ocr_completed=*/false,
                              /*create_empty_ocr_results=*/false));
}

// When Searchify ran on the image-only page, its result is announced instead
// of the OCR feature notification.
TEST_F(PdfOcrTest, SearchifyResultOnPartiallyInaccessiblePdf) {
  page_count_ = 2;
  CreatePdfAccessibilityTree();
  SendViewportAndDocInfo();
  // Searchify ran on page 0 but found no text.
  SetUpImageOnlyPage(/*page_index=*/0);
  page_info_.is_searchified = true;
  SendPage();
  SetUpTextAndImagePage(/*page_index=*/1);
  SendPage();
  WaitForThreadTasks();

  ASSERT_NO_FATAL_FAILURE(
      CheckRootAndStatusNodes(pdf_accessibility_tree_->GetRoot(), page_count_,
                              /*is_pdf_ocr_test=*/true,
                              /*is_ocr_completed=*/true,
                              /*create_empty_ocr_results=*/true));
}

// Reloading the tree must not keep the image-only page state of the previous
// load.
TEST_F(PdfOcrTest, NoFeatureNotificationAfterReloadWithAccessiblePage) {
  CreatePdfAccessibilityTree();
  SendViewportAndDocInfo();
  SetUpImageOnlyPage(/*page_index=*/0);
  SendPage();
  WaitForThreadTasks();
  ASSERT_NO_FATAL_FAILURE(
      CheckRootAndStatusNodes(pdf_accessibility_tree_->GetRoot(), page_count_,
                              /*is_pdf_ocr_test=*/true,
                              /*is_ocr_completed=*/false,
                              /*create_empty_ocr_results=*/false));

  SendViewportAndDocInfo();
  SetUpTextAndImagePage(/*page_index=*/0);
  SendPage();
  WaitForThreadTasks();

  const ui::AXNode* root_node = pdf_accessibility_tree_->GetRoot();
  ASSERT_TRUE(root_node);
  ASSERT_NO_FATAL_FAILURE(
      CheckRootAndStatusNodes(root_node, page_count_,
                              /*is_pdf_ocr_test=*/false,
                              /*is_ocr_completed=*/false,
                              /*create_empty_ocr_results=*/false));
  ASSERT_NO_FATAL_FAILURE(
      CheckPageNode(root_node->GetChildAtIndex(1), /*expect_text=*/true));
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_PDF_LOADED_TO_A11Y_TREE),
      GetStatusNode()->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

class PdfAccessibilityTreeAsyncActionsTest : public PdfAccessibilityTreeTest {
 public:
  PdfAccessibilityTreeAsyncActionsTest() {
    feature_list_.InitAndEnableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for crbug.com/580855300: when a PDF iframe is display:none
// and style-dirty, AccessibilityModeChanged and DocInfo/PageInfo must defer
// without forcing layout or hitting
// LocalFrameView::updateLifecyclePhasesInternal() reentrance, and materialize
// completely once revealed via display:block.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       DisplayNoneDeferralModeDocInfoAndUnhide) {
  FrameAXEnv env = LoadChildIframeWithAX(kPdfIframeHtml);
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  ASSERT_FALSE(container.GetElement().IsNull());
  PdfAccessibilityTree hidden_pdf_tree(env.render_frame, &action_handler_,
                                       &image_fetcher_, &container);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));

  // Hide the iframe with display:none, flush parent, and leave child dirty.
  ExecuteJavaScriptForTests(
      "document.getElementById('pdf_frame').style.display = 'none';");
  GetWebFrameWidget()->UpdateAllLifecyclePhases(
      blink::DocumentUpdateReason::kTest);
  ExecuteJavaScriptForTests(
      "document.getElementById('pdf_frame').contentDocument"
      ".getElementById('plugin').style.width = '240px';");
  WaitForThreadTasks();

  // While hidden/dirty, queue DocInfo, ViewportInfo, PageInfo, and mode change.
  PopulateSinglePageAndSend(&hidden_pdf_tree);
  hidden_pdf_tree.AccessibilityModeChanged(ui::kAXModeComplete);
  WaitForThreadTasks();
  EXPECT_EQ(nullptr, hidden_pdf_tree.GetRoot());

  // Un-hide the iframe and pump lifecycle + AX.
  ExecuteJavaScriptForTests(
      "document.getElementById('pdf_frame').style.display = 'block';");
  ASSERT_TRUE(PumpLayoutAndAX(env));

  const ui::AXNode* root_node = hidden_pdf_tree.GetRoot();
  ASSERT_NE(nullptr, root_node);
  EXPECT_EQ(ax::mojom::Role::kPdfRoot, root_node->GetRole());
  EXPECT_EQ(2u, root_node->GetChildCount());
  EXPECT_EQ(0, action_handler_.load_or_reload_count());
}

// Disabling accessibility while an iframe is display:none cancels async
// updates parked in the post-layout queue; destroying an attached main-frame
// tree while its plugin element is hidden with display:none clears
// PluginTreeSource cleanly before subsequent serialization (child iframes in
// this fixture do not have FakeRenderAccessibilityHost bound).
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       DisplayNoneModeOffCancelsQueuedUpdatesAndTeardownClearsSource) {
  // Part 1: Hide the iframe BEFORE creating the tree so initial setup defers,
  // then queue DocInfo and turn accessibility mode off while keeping the tree
  // alive.
  {
    FrameAXEnv env = LoadChildIframeWithAX(kPdfIframeHtml);
    ExecuteJavaScriptForTests(
        "document.getElementById('pdf_frame').style.display = 'none';");
    GetWebFrameWidget()->UpdateAllLifecyclePhases(
        blink::DocumentUpdateReason::kTest);
    WaitForThreadTasks();

    TestWebPluginContainer container(env.doc.GetElementById("plugin"));
    ASSERT_FALSE(container.GetElement().IsNull());
    auto hidden_pdf_tree = std::make_unique<PdfAccessibilityTree>(
        env.render_frame, &action_handler_, &image_fetcher_, &container);
    WaitForThreadTasks();
    EXPECT_EQ(0, action_handler_.enable_count());

    hidden_pdf_tree->SetAccessibilityDocInfo(CreateAccessibilityDocInfo());
    hidden_pdf_tree->AccessibilityModeChanged(ui::AXMode());

    // Revealing the frame while the tree is still alive must NOT materialize
    // the canceled DocInfo or trigger Enable/LoadOrReload callbacks.
    ExecuteJavaScriptForTests(
        "document.getElementById('pdf_frame').style.display = 'block';");
    ASSERT_TRUE(PumpLayoutAndAX(env));
    EXPECT_EQ(nullptr, hidden_pdf_tree->GetRoot());
    EXPECT_EQ(0, action_handler_.enable_count());
    EXPECT_EQ(0, action_handler_.load_or_reload_count());
  }

  // Part 2: Attach a live tree first so Blink's AXObjectCache holds this tree
  // source, then hide the plugin element (so GetPluginContainerAXObject() is
  // unavailable during teardown), destroy the tree, reveal the element, and
  // serialize to confirm the destructor cleared the plugin tree source.
  FrameAXEnv main_env = LoadMainFrameWithAX(R"HTML(
      <embed id="plugin" type="application/pdf"
             style="width: 100px; height: 100px;">
  )HTML");
  TestWebPluginContainer main_container(main_env.doc.GetElementById("plugin"));
  ASSERT_FALSE(main_container.GetElement().IsNull());
  fake_ax_host_->reset_saw_pdf_root();
  auto attached_pdf_tree = std::make_unique<PdfAccessibilityTree>(
      main_env.render_frame, &action_handler_, &image_fetcher_,
      &main_container);
  PopulateSinglePageAndSend(attached_pdf_tree.get());
  ASSERT_TRUE(DrainPostLayoutCallbacks(main_env.doc));
  ASSERT_TRUE(PumpLayoutAndAX(main_env));
  ASSERT_NE(nullptr, attached_pdf_tree->GetRoot());
  EXPECT_TRUE(fake_ax_host_->saw_pdf_root());

  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.display = 'none';");
  ASSERT_TRUE(PumpLayoutAndAX(main_env));
  attached_pdf_tree.reset();

  fake_ax_host_->reset_saw_pdf_root();
  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.display = 'block';");
  ASSERT_TRUE(PumpLayoutAndAX(main_env));
  EXPECT_FALSE(fake_ax_host_->saw_pdf_root());
}

// Ignored display:none <embed> is rejected by GetPluginContainerAXObject(),
// defers attachment and incoming payloads while hidden, and attaches once
// revealed via display:block.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       DisplayNoneEmbedDefersUntilRevealed) {
  FrameAXEnv env = LoadMainFrameWithAX(kHiddenEmbedHtml);
  blink::WebElement hidden_elem = env.doc.GetElementById("hidden_embed");
  ASSERT_FALSE(hidden_elem.IsNull());

  blink::WebAXObject hidden_ax =
      blink::WebAXObject::FromWebNode(hidden_elem, /*update_layout=*/false);
  ASSERT_FALSE(hidden_ax.IsDetached());
  EXPECT_FALSE(hidden_ax.IsIncludedInTree());

  TestWebPluginContainer hidden_container(hidden_elem);
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &hidden_container);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  EXPECT_EQ(0, action_handler_.enable_count());
  EXPECT_EQ(0, action_handler_.load_or_reload_count());

  fake_ax_host_->reset_saw_pdf_root();
  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  EXPECT_EQ(nullptr, pdf_tree.GetRoot());
  EXPECT_FALSE(fake_ax_host_->saw_pdf_root());

  // Reveal the <embed>: serialization observer wakes reload, and fresh plugin
  // payloads materialize and stitch the PDF accessibility tree cleanly.
  ExecuteJavaScriptForTests(
      "document.getElementById('hidden_embed').style.display = 'block';");
  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_EQ(0, action_handler_.enable_count());
  EXPECT_EQ(1, action_handler_.load_or_reload_count());

  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_TRUE(PumpLayoutAndAX(env));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());
  EXPECT_TRUE(fake_ax_host_->saw_pdf_root());
}

// When a plugin element is pruned behind an active aria-modal="true" dialog on
// a clean document, initial attachment defers and removing the modal wakes
// EnableAccessibility() via RenderAccessibility::AddSerializationObserver().
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       HiddenBehindAriaModalEnablesOnReveal) {
  web_view_->GetSettings()->SetAriaModalPrunesAXTree(true);
  FrameAXEnv env = LoadMainFrameWithAX(R"HTML(
      <div id="modal" role="dialog" aria-modal="true">
        <button id="modal_btn">OK</button>
      </div>
      <div id="plugin">p</div>
  )HTML");
  ExecuteJavaScriptForTests("document.getElementById('modal_btn').focus();");
  ASSERT_TRUE(PumpLayoutAndAX(env));

  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  ASSERT_FALSE(container.GetElement().IsNull());
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  EXPECT_EQ(0, action_handler_.enable_count());
  EXPECT_EQ(0, action_handler_.load_or_reload_count());

  ExecuteJavaScriptForTests("document.getElementById('modal').remove();");
  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_EQ(1, action_handler_.enable_count());
  EXPECT_EQ(0, action_handler_.load_or_reload_count());
}

// ViewportInfo arriving while hidden still updates root transform & selection.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       ViewportUpdateWhileHiddenUpdatesTransformAndSelection) {
  FrameAXEnv env = LoadMainFrameWithAX(
      R"HTML(<div id="wrap"><div id="plugin">p</div></div>)HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());

  ExecuteJavaScriptForTests(
      "document.getElementById('wrap').style.contentVisibility = 'hidden';");
  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_FALSE(blink::WebAXObject::FromWebNode(container.GetElement(),
                                               /*update_layout=*/false)
                   .IsIncludedInTree());

  viewport_info_.zoom = 2.5;
  viewport_info_.selection.start = {0, 0};
  viewport_info_.selection.end = {0, 5};
  pdf_tree.SetAccessibilityViewportInfo(viewport_info_);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));

  const ui::AXNodeData& root_data = pdf_tree.GetRoot()->data();
  ASSERT_TRUE(root_data.relative_bounds.transform);
  EXPECT_FLOAT_EQ(2.5f, root_data.relative_bounds.transform->rc(0, 0));
  EXPECT_NE(ui::kInvalidAXNodeID,
            pdf_tree.tree_data_for_testing().sel_anchor_object_id);
  EXPECT_EQ(5, pdf_tree.tree_data_for_testing().sel_focus_offset);
}

// Synchronous callers of GetPluginContainerAXObject() (e.g. ShowContextMenu())
// bail out cleanly when Blink layout or AX is dirty without flushing layout.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       ShowContextMenuUnderDirtyLayoutDoesNotCrash) {
  {
    FrameAXEnv env =
        LoadMainFrameWithAX(R"HTML(<div id="plugin">PDF Plugin</div>)HTML");
    TestWebPluginContainer container(env.doc.GetElementById("plugin"));
    PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                  &image_fetcher_, &container);
    PopulateSinglePageAndSend(&pdf_tree);
    ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
    ASSERT_NE(nullptr, pdf_tree.GetRoot());

    ExecuteJavaScriptForTests(
        "document.getElementById('plugin').style.width = '300px';");
    EXPECT_FALSE(blink::WebAXObject::IsLayoutClean(env.doc));
    EXPECT_FALSE(pdf_tree.ShowContextMenu());
    EXPECT_FALSE(blink::WebAXObject::IsLayoutClean(env.doc));

    ASSERT_TRUE(PumpLayoutAndAX(env));
    ExecuteJavaScriptForTests(
        "document.getElementById('plugin').setAttribute('aria-label', "
        "'Updated');");
    EXPECT_TRUE(blink::WebAXObject::IsDirty(env.doc));
    EXPECT_FALSE(pdf_tree.ShowContextMenu());

    ASSERT_TRUE(PumpLayoutAndAX(env));
    EXPECT_TRUE(pdf_tree.ShowContextMenu());
  }

  // Same-process iframe: dirtying the parent frame or hiding the iframe with
  // display:none must also make IsLayoutClean() return false and prevent
  // ShowContextMenu() from synchronously flushing layout.
  FrameAXEnv iframe_env = LoadChildIframeWithAX(
      "<div id='spacer' style='height:10px'></div>"
      "<iframe id='pdf_frame' srcdoc=\"<div id='plugin'>p</div>\"></iframe>");
  TestWebPluginContainer iframe_container(
      iframe_env.doc.GetElementById("plugin"));
  ASSERT_FALSE(iframe_container.GetElement().IsNull());
  TestPdfAccessibilityActionHandler iframe_action_handler;
  PdfAccessibilityTree iframe_pdf_tree(iframe_env.render_frame,
                                       &iframe_action_handler, &image_fetcher_,
                                       &iframe_container);
  PopulateSinglePageAndSend(&iframe_pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(iframe_env.doc));
  ASSERT_NE(nullptr, iframe_pdf_tree.GetRoot());
  EXPECT_TRUE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  EXPECT_TRUE(iframe_pdf_tree.ShowContextMenu());

  // 1. Dirty parent layout (with parent style clean via getComputedStyle on a
  // non-layout property so the child Document's own NeedsLayoutTreeUpdate()
  // does not see the parent's dirty layout).
  ASSERT_TRUE(PumpLayoutAndAX(iframe_env));
  EXPECT_TRUE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  ExecuteJavaScriptForTests(
      "var s = document.getElementById('spacer');"
      "s.style.height = '80px';"
      "getComputedStyle(s).color;");
  EXPECT_FALSE(
      blink::WebAXObject::IsLayoutClean(GetMainFrame()->GetDocument()));
  EXPECT_FALSE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  EXPECT_FALSE(iframe_pdf_tree.ShowContextMenu());
  EXPECT_FALSE(
      blink::WebAXObject::IsLayoutClean(GetMainFrame()->GetDocument()));

  // 2. Hide iframe with display:none and flush parent lifecycle: the child
  // LocalFrameView is detached so IsLayoutClean() and ShowContextMenu() both
  // return false.
  ASSERT_TRUE(PumpLayoutAndAX(iframe_env));
  ExecuteJavaScriptForTests(
      "var f = document.getElementById('pdf_frame');"
      "f.style.display = 'none';"
      "getComputedStyle(f).color;");
  EXPECT_FALSE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  EXPECT_FALSE(iframe_pdf_tree.ShowContextMenu());
  GetWebFrameWidget()->UpdateAllLifecyclePhases(
      blink::DocumentUpdateReason::kTest);
  WaitForThreadTasks();
  EXPECT_FALSE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  EXPECT_FALSE(iframe_pdf_tree.ShowContextMenu());

  // 3. Reveal iframe and pump layout/AX: ShowContextMenu() succeeds again.
  ExecuteJavaScriptForTests(
      "document.getElementById('pdf_frame').style.display = 'block';");
  ASSERT_TRUE(PumpLayoutAndAX(iframe_env));
  EXPECT_TRUE(blink::WebAXObject::IsLayoutClean(iframe_env.doc));
  EXPECT_TRUE(iframe_pdf_tree.ShowContextMenu());
}

// A loaded PDF preserves its plugin tree source across content-visibility:
// hidden -> visible rebuilds of the <embed> AXObject.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       LoadedPdfSurvivesContentVisibilityHideAndReveal) {
  FrameAXEnv env = LoadMainFrameWithAX(R"HTML(
      <div id="wrap">
        <embed id="plugin" type="application/pdf"
               style="width: 100px; height: 100px;">
      </div>
  )HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_TRUE(PumpLayoutAndAX(env));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_TRUE(fake_ax_host_->saw_pdf_root());

  ExecuteJavaScriptForTests(
      "document.getElementById('wrap').style.contentVisibility = 'hidden';");
  ASSERT_TRUE(PumpLayoutAndAX(env));

  // Even while the <embed> is out of the AX tree, firing the 1-second status
  // reset timer must still clear loaded-status attributes in `tree_` so stale
  // live-region attributes do not linger when the embed returns.
  task_environment_.AdvanceClock(base::Seconds(1));
  WaitForThreadTasks();
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  const ui::AXNode* status_node =
      pdf_tree.GetRoot()->GetChildAtIndex(0)->GetChildAtIndex(0);
  EXPECT_FALSE(
      status_node->HasStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_FALSE(
      status_node->HasStringAttribute(ax::mojom::StringAttribute::kLiveStatus));

  fake_ax_host_->reset_saw_pdf_root();
  ExecuteJavaScriptForTests(
      "document.getElementById('wrap').style.contentVisibility = 'visible';");
  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_TRUE(fake_ax_host_->saw_pdf_root());
}

TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       PageInfoAfterHiddenDocInfoAndRevealDoesNotCrash) {
  FrameAXEnv env = LoadMainFrameWithAX(kHiddenWrapPluginHtml);
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));

  // DocInfo arrives while hidden -> dropped (doc_node_ stays null).
  page_count_ = 1;
  pdf_tree.SetAccessibilityDocInfo(CreateAccessibilityDocInfo());
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_EQ(nullptr, pdf_tree.GetRoot());

  // Reveal container and send PageInfo(0) before a reload completes.
  ExecuteJavaScriptForTests(
      "document.getElementById('wrap').style.contentVisibility = 'visible';");
  GetWebFrameWidget()->UpdateAllLifecyclePhases(
      blink::DocumentUpdateReason::kTest);
  env.ax_context->UpdateAXForAllDocuments();

  EnsureSinglePageData();
  pdf_tree.SetAccessibilityPageInfo(page_info_, text_runs_, chars_,
                                    page_objects_);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  EXPECT_EQ(nullptr, pdf_tree.GetRoot());
}

TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       QueuedStatusResetBehindReloadIsCanceled) {
  FrameAXEnv env =
      LoadMainFrameWithAX(R"HTML(<div id="plugin">PDF Plugin</div>)HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());

  // Dirty layout so Blink holds queued callbacks, enqueue a reload DocInfo,
  // then let the 1s status reset timer fire behind the reload DocInfo.
  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.width = '300px';");
  pdf_tree.SetAccessibilityDocInfo(CreateAccessibilityDocInfo());
  task_environment_.AdvanceClock(base::Seconds(1));
  WaitForThreadTasks();

  ASSERT_TRUE(PumpLayoutAndAX(env));
  const ui::AXNode* root = pdf_tree.GetRoot();
  ASSERT_NE(nullptr, root);
  const ui::AXNode* status_node = root->GetChildAtIndex(0)->GetChildAtIndex(0);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_PDF_LOADING_TO_A11Y_TREE),
            status_node->GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("polite", status_node->GetStringAttribute(
                          ax::mojom::StringAttribute::kLiveStatus));
}

// With `allow_unthrottle = false`, a PDF opened in a background (hidden) page
// with dirty layout intentionally defers loading its accessibility tree until
// the page becomes visible, then builds cleanly once revealed.
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       BackgroundHiddenPageDefersPdfTreeUntilRevealed) {
  FrameAXEnv env =
      LoadMainFrameWithAX(R"HTML(<div id="plugin">PDF Plugin</div>)HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));

  web_view_->SetVisibilityState(blink::mojom::PageVisibilityState::kHidden,
                                /*is_initial_state=*/false);
  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.width = '300px';");

  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  PopulateSinglePageAndSend(&pdf_tree);
  WaitForThreadTasks();
  EXPECT_EQ(0, action_handler_.enable_count());
  EXPECT_EQ(nullptr, pdf_tree.GetRoot());

  web_view_->SetVisibilityState(blink::mojom::PageVisibilityState::kVisible,
                                /*is_initial_state=*/false);
  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_EQ(1, action_handler_.enable_count());
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());
}

// Regression test for Print Preview reload across accessibility mode off/on:
// after an N1-page document finishes loading (next_page_index_ == page_count_
// == N1), toggling accessibility off while a reload with N2 > N1 pages drops
// its DocInfo, then toggling accessibility back on while a PageInfo(N1) from
// the newer load queues behind RetryPendingAccessibilityLoad must NOT hit
// CHECK_LT(page_index, page_count_).
TEST_F(PdfAccessibilityTreeAsyncActionsTest,
       StalePageInfoAfterModeToggleAndReloadDoesNotCrash) {
  FrameAXEnv env =
      LoadMainFrameWithAX(R"HTML(<div id="plugin">PDF Plugin</div>)HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  PopulateSinglePageAndSend(&pdf_tree);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  ASSERT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());

  // Toggle accessibility OFF, then reload with N2 = 2 > N1 = 1 pages while
  // accessibility is off (DocInfo is dropped by PostAfterAXLayoutClean()).
  env.render_frame->SetAccessibilityModeForTest(ui::AXMode());
  page_count_ = 2;
  pdf_tree.SetAccessibilityDocInfo(CreateAccessibilityDocInfo());

  // Dirty layout so RetryPendingAccessibilityLoad waits for the first clean
  // frame after mode turns back ON, then deliver PageInfo(N1 = 1) during that
  // wait so it queues right behind RetryPendingAccessibilityLoad.
  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.width = '300px';");
  env.render_frame->SetAccessibilityModeForTest(ui::kAXModeComplete);
  page_info_.page_index = 1;
  pdf_tree.SetAccessibilityPageInfo(page_info_, text_runs_, chars_,
                                    page_objects_);

  ASSERT_TRUE(PumpLayoutAndAX(env));
  EXPECT_EQ(1, action_handler_.load_or_reload_count());
  // The stale PageInfo(1) must be ignored instead of crashing or mutating the
  // old 1-page tree; a subsequent reload DocInfo + pages applies cleanly.
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());

  page_count_ = 2;
  pdf_tree.SetAccessibilityDocInfo(CreateAccessibilityDocInfo());
  pdf_tree.SetAccessibilityViewportInfo(viewport_info_);
  page_info_.page_index = 0;
  pdf_tree.SetAccessibilityPageInfo(page_info_, text_runs_, chars_,
                                    page_objects_);
  page_info_.page_index = 1;
  pdf_tree.SetAccessibilityPageInfo(page_info_, text_runs_, chars_,
                                    page_objects_);
  ASSERT_TRUE(DrainPostLayoutCallbacks(env.doc));
  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(3u, pdf_tree.GetRoot()->GetChildCount());
}

class PdfAccessibilityTreeAsyncActionsDisabledTest
    : public PdfAccessibilityTreeTest {
 public:
  PdfAccessibilityTreeAsyncActionsDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PdfAccessibilityTreeAsyncActionsDisabledTest,
       AsyncUpdatesKillSwitchFallsBackToLegacy) {
  FrameAXEnv env =
      LoadMainFrameWithAX(R"HTML(<div id="plugin">PDF Plugin</div>)HTML");
  TestWebPluginContainer container(env.doc.GetElementById("plugin"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  ExecuteJavaScriptForTests(
      "document.getElementById('plugin').style.width = '300px';");
  PopulateSinglePageAndSend(&pdf_tree);
  WaitForThreadTasks();

  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());
}

TEST_F(PdfAccessibilityTreeAsyncActionsDisabledTest,
       DisplayNoneEmbedAttachesOnLegacyPath) {
  FrameAXEnv env = LoadMainFrameWithAX(kHiddenEmbedHtml);
  TestWebPluginContainer container(env.doc.GetElementById("hidden_embed"));
  PdfAccessibilityTree pdf_tree(env.render_frame, &action_handler_,
                                &image_fetcher_, &container);
  EXPECT_EQ(1, action_handler_.enable_count());

  ExecuteJavaScriptForTests(
      "document.getElementById('hidden_embed').style.display = 'block';");
  PopulateSinglePageAndSend(&pdf_tree);
  WaitForThreadTasks();

  ASSERT_NE(nullptr, pdf_tree.GetRoot());
  EXPECT_EQ(2u, pdf_tree.GetRoot()->GetChildCount());
}

}  // namespace pdf
