// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.h"

#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_log.h"
#include "base/test/scoped_feature_list.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/frame/frame_ad_evidence.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-blink.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-blink.h"
#include "third_party/blink/public/web/web_autofill_client.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/accessibility/ax_context.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/exported/web_page_popup_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/internal_popup_menu.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/hit_test_request.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/map_coordinates_flags.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/scroll/scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_supplement.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/graphics/visual_rect_flags.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/display/screen_info.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/quad_f.h"
#include "ui/gfx/geometry/rect_conversions.h"

namespace blink {
using ClickabilityReason = mojom::blink::AIPageContentClickabilityReason;
using InteractionDisabledReason =
    mojom::blink::AIPageContentInteractionDisabledReason;

namespace {

constexpr gfx::Size kWindowSize{1000, 1000};
constexpr char kSmallImage[] =
    "data:image/jpeg;base64,/9j/4AAQSkZJRgABAQAAAQABAAD/"
    "2wBDAAMCAgICAgMCAgIDAwMDBAYEBAQEBAgGBgUGCQgKCgkICQkKDA8MCgsOCwkJDRENDg8QEB"
    "EQCgwSExIQEw8QEBD/"
    "2wBDAQMDAwQDBAgEBAgQCwkLEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEB"
    "AQEBAQEBAQEBAQEBD/wAARCAABAAEDASIAAhEBAxEB/"
    "8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/"
    "8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2J"
    "yggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDh"
    "IWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+"
    "Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/"
    "8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnL"
    "RChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6g"
    "oOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uP"
    "k5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD+/iiiigD/2Q==";

class AIPageContentAgentTest : public testing::Test {
 public:
  AIPageContentAgentTest() = default;
  ~AIPageContentAgentTest() override = default;

  void SetUp() override {
    helper_.InitializeWithSettings(&UpdateWebSettings);
    helper_.Resize(kWindowSize);
    helper_.LoadAhem();
    ASSERT_TRUE(helper_.LocalMainFrame());
  }

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

  void LoadAhem() {
    helper_.LoadAhem();
    test::RunPendingTasks();
    helper_.LocalMainFrame()
        ->GetFrame()
        ->GetDocument()
        ->View()
        ->UpdateAllLifecyclePhasesForTest();
  }

  void CheckListItemWithText(const mojom::blink::AIPageContentNode& node,
                             const String& expected_text) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kListItem);
    EXPECT_EQ(node.children_nodes.size(), 1u);
    CheckTextNode(*node.children_nodes[0], expected_text);
  }

  void CheckTextNode(const mojom::blink::AIPageContentNode& node,
                     const String& expected_text) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kText);
    ASSERT_TRUE(attributes.text_info);
    EXPECT_EQ(attributes.text_info->text_content, expected_text);
  }

  void CheckTextChildren(const mojom::blink::AIPageContentNode& node,
                         std::initializer_list<String> expected_texts) {
    ASSERT_EQ(node.children_nodes.size(), expected_texts.size());
    wtf_size_t index = 0;
    for (const String& expected : expected_texts) {
      CheckTextNode(*node.children_nodes[index++], expected);
    }
  }

  bool TreeContainsTextSubstring(const mojom::blink::AIPageContentNode& node,
                                 const String& substring) {
    // Many tests only care that sensitive content does (or does not) appear
    // anywhere in the extracted tree. Implement a small recursive helper to
    // reduce coupling to the exact tree structure.
    //
    // Note: we intentionally check substrings rather than exact matches because
    // extracted text nodes sometimes include newlines inserted by layout.
    const auto& attributes = *node.content_attributes;
    if (attributes.attribute_type ==
            mojom::blink::AIPageContentAttributeType::kText &&
        attributes.text_info &&
        attributes.text_info->text_content.contains(substring)) {
      return true;
    }

    for (const auto& child : node.children_nodes) {
      if (TreeContainsTextSubstring(*child, substring)) {
        return true;
      }
    }
    return false;
  }

  const mojom::blink::AIPageContentNode* FindFormControlNodeWithTextSubstring(
      const mojom::blink::AIPageContentNode& node,
      const String& substring) {
    const auto& attributes = *node.content_attributes;
    if (attributes.attribute_type ==
            mojom::blink::AIPageContentAttributeType::kFormControl &&
        TreeContainsTextSubstring(node, substring)) {
      return &node;
    }

    for (const auto& child : node.children_nodes) {
      if (const auto* match =
              FindFormControlNodeWithTextSubstring(*child, substring)) {
        return match;
      }
    }
    return nullptr;
  }

  void CheckTextSize(const mojom::blink::AIPageContentNode& node,
                     mojom::blink::AIPageContentTextSize expected_text_size) {
    const auto& attributes = *node.content_attributes;
    ASSERT_TRUE(attributes.text_info);
    EXPECT_EQ(attributes.text_info->text_style->text_size, expected_text_size);
  }

  void CheckTextEmphasis(const mojom::blink::AIPageContentNode& node,
                         bool expected_has_emphasis) {
    const auto& attributes = *node.content_attributes;
    ASSERT_TRUE(attributes.text_info);
    EXPECT_EQ(attributes.text_info->text_style->has_emphasis,
              expected_has_emphasis);
  }

  void CheckTextColor(const mojom::blink::AIPageContentNode& node,
                      RGBA32 expected_color) {
    const auto& attributes = *node.content_attributes;
    ASSERT_TRUE(attributes.text_info);
    EXPECT_EQ(attributes.text_info->text_style->color, expected_color);
  }

  void CheckImageNode(const mojom::blink::AIPageContentNode& node,
                      const String& expected_caption,
                      const KURL& expected_url) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kImage);
    ASSERT_TRUE(attributes.image_info);
    EXPECT_EQ(attributes.image_info->image_caption, expected_caption);
    EXPECT_EQ(attributes.image_info->url, expected_url);
  }

  void CheckAnchorNode(
      const mojom::blink::AIPageContentNode& node,
      const blink::KURL& expected_url,
      const Vector<mojom::blink::AIPageContentAnchorRel>& expected_rels) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kAnchor);
    ASSERT_TRUE(attributes.anchor_data);
    EXPECT_EQ(attributes.anchor_data->url, expected_url);
    ASSERT_EQ(attributes.anchor_data->rel.size(), expected_rels.size());
    for (wtf_size_t i = 0; i < expected_rels.size(); ++i) {
      EXPECT_EQ(attributes.anchor_data->rel[i], expected_rels[i]);
    }
  }

  void CheckTableNode(const mojom::blink::AIPageContentNode& node,
                      String expected_table_name = String()) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kTable);
    ASSERT_TRUE(attributes.table_data);
    if (!expected_table_name.IsNull()) {
      EXPECT_EQ(attributes.table_data->table_name, expected_table_name);
    }
  }

  void CheckTableCellNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kTableCell);
  }

  void CheckTableRowNode(
      const mojom::blink::AIPageContentNode& node,
      const mojom::blink::AIPageContentTableRowType& expected_row_type) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kTableRow);
    ASSERT_TRUE(attributes.table_row_data);
    EXPECT_EQ(attributes.table_row_data->row_type, expected_row_type);
  }

  void CheckContainerNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kContainer);
  }

  void CheckModalDialogNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kDialogModal);
  }

  void CheckModelessDialogNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kDialogModeless);
  }

  void CheckLabelNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kLabel);
  }

  void CheckLabelWithText(const mojom::blink::AIPageContentNode& node,
                          const String& expected_text) {
    CheckLabelNode(node);
    ASSERT_EQ(node.children_nodes.size(), 1u);
    CheckTextNode(*node.children_nodes[0], expected_text);
  }

  void CheckMathNode(const mojom::blink::AIPageContentNode& node,
                     const String& expected_stripped_mathml,
                     bool expected_is_block) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kMath);
    ASSERT_TRUE(attributes.math_data);
    if (!expected_stripped_mathml.IsNull()) {
      EXPECT_EQ(attributes.math_data->stripped_mathml,
                expected_stripped_mathml);
    } else {
      EXPECT_TRUE(attributes.math_data->stripped_mathml.IsNull());
    }
    EXPECT_EQ(attributes.math_data->is_block, expected_is_block);
  }

  void CheckHeadingNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kHeading);
  }

  void CheckParagraphNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kParagraph);
  }

  void CheckUnorderedListNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kUnorderedList);
  }

  void CheckOrderedListNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kOrderedList);
  }

  void CheckAnnotatedRole(
      const mojom::blink::AIPageContentNode& node,
      const mojom::blink::AIPageContentAnnotatedRole& expected_role) {
    const auto& attributes = *node.content_attributes;
    ASSERT_EQ(attributes.annotated_roles.size(), 1u);
    EXPECT_EQ(attributes.annotated_roles[0], expected_role);
  }

  void CheckAnnotatedRoles(
      const mojom::blink::AIPageContentNode& node,
      const std::vector<mojom::blink::AIPageContentAnnotatedRole>&
          expected_roles) {
    const auto& attributes = *node.content_attributes;
    ASSERT_EQ(attributes.annotated_roles.size(), expected_roles.size());
    EXPECT_THAT(attributes.annotated_roles,
                testing::UnorderedElementsAreArray(expected_roles));
  }

  void CheckGeometry(const mojom::blink::AIPageContentNode& node,
                     const gfx::Rect& expected_outer_bounding_box,
                     const gfx::Rect& expected_visible_bounding_box) {
    const auto& geometry = *node.content_attributes->geometry;
    EXPECT_EQ(geometry.outer_bounding_box, expected_outer_bounding_box);
    EXPECT_EQ(geometry.visible_bounding_box, expected_visible_bounding_box);
  }

  void CheckFormControlNode(
      const mojom::blink::AIPageContentNode& node,
      const mojom::blink::FormControlType& expected_form_control_type) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kFormControl);
    EXPECT_EQ(attributes.form_control_data->form_control_type,
              expected_form_control_type);
  }

  const mojom::blink::AIPageContentNode& GetSingleTableCell(
      const mojom::blink::AIPageContentNode& table) {
    CheckTableNode(table);
    EXPECT_EQ(table.children_nodes.size(), 1u);

    const auto& table_row = *table.children_nodes[0];
    CheckTableRowNode(table_row,
                      mojom::blink::AIPageContentTableRowType::kBody);
    EXPECT_EQ(table_row.children_nodes.size(), 1u);

    const auto& table_cell = *table_row.children_nodes[0];
    CheckTableCellNode(table_cell);
    return table_cell;
  }

  void CheckIframeNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kIframe);
  }

  void CheckRootNode(const mojom::blink::AIPageContentNode& node) {
    const auto& attributes = *node.content_attributes;
    EXPECT_EQ(attributes.attribute_type,
              mojom::blink::AIPageContentAttributeType::kRoot);
  }

  void CheckAlmostEquals(const gfx::Point& actual, const gfx::Point& expected) {
    // Allow 1px difference for rounding.
    const int kTolerance = 1;
    EXPECT_LE(abs(actual.x() - expected.x()), kTolerance)
        << "actual : " << actual.ToString()
        << ", expected: " << expected.ToString();
    EXPECT_LE(abs(actual.y() - expected.y()), kTolerance)
        << "actual : " << actual.ToString()
        << ", expected: " << expected.ToString();
  }

  void GetAIPageContentWithActionableElements() {
    auto options = GetAIPageContentOptionsForTest();
    options->mode = mojom::blink::AIPageContentMode::kActionableElements;
    GetAIPageContent(std::move(options));
  }

  static mojom::blink::AIPageContentOptionsPtr
  GetAIPageContentOptionsForTest() {
    auto options = mojom::blink::AIPageContentOptions::New();
    options->on_critical_path = true;
    options->mode = mojom::blink::AIPageContentMode::kDefault;
    return options;
  }

  static void SetNodeIdAllowlistForTest(
      mojom::blink::AIPageContentOptionsPtr& options,
      std::initializer_list<mojom::blink::AIPageContentAttributeType>
          allowlisted_attribute_types) {
    // Centralize node-id options setup so test bodies focus on policy intent.
    // `emplace()` means the policy is explicitly requested for this test.
    options->node_id_allowlist.emplace();
    for (const auto attribute_type : allowlisted_attribute_types) {
      options->node_id_allowlist->push_back(attribute_type);
    }
  }

  static mojom::blink::AIPageContentOptionsPtr CreateNodeIdPolicyOptionsForTest(
      std::initializer_list<mojom::blink::AIPageContentAttributeType>
          allowlisted_attribute_types = {},
      mojom::blink::AIPageContentMode mode =
          mojom::blink::AIPageContentMode::kDefault) {
    auto options = GetAIPageContentOptionsForTest();
    options->mode = mode;
    SetNodeIdAllowlistForTest(options, allowlisted_attribute_types);
    return options;
  }

  static mojom::blink::AIPageContentOptionsPtr CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode mode) {
    return CreateNodeIdPolicyOptionsForTest(
        /*allowlisted_attribute_types=*/{}, mode);
  }

  void LoadNodeIdPolicyParagraphFixture() {
    // Shared fixture for default-mode type-policy tests. Keeping this in one
    // helper makes test intent clearer and avoids repeated HTML boilerplate.
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame(),
        "<body>"
        "  <p id='paragraph'>visible paragraph text</p>"
        "</body>",
        url_test_helpers::ToKURL("http://foobar.com"));
  }

  void GetAIPageContent(
      mojom::blink::AIPageContentOptionsPtr options = nullptr) {
    auto* agent = AIPageContentAgent::GetOrCreateForTesting(
        *helper_.LocalMainFrame()->GetFrame()->GetDocument());
    EXPECT_TRUE(agent);

    last_options_ = options ? std::move(options) : default_options_->Clone();
    auto content = agent->GetAIPageContentInternal(*last_options_);
    CHECK(content);
    CHECK(content->root_node);

    // Always validate serialization.
    mojom::blink::AIPageContentPtr output;
    EXPECT_TRUE(
        mojo::test::SerializeAndDeserialize<mojom::blink::AIPageContent>(
            content, output));

    last_content_ = std::move(content);
  }

  void FireMouseMoveEvent(const gfx::PointF& point) {
    EventHandler& event_handler =
        helper_.LocalMainFrame()->GetFrame()->GetEventHandler();
    WebMouseEvent event(WebInputEvent::Type::kMouseMove, point, point,
                        WebPointerProperties::Button::kLeft, 0,
                        WebInputEvent::kLeftButtonDown,
                        WebInputEvent::GetStaticTimeStampForTests());
    event.SetFrameScale(1);
    event_handler.HandleMouseMoveEvent(event, Vector<WebMouseEvent>(),
                                       Vector<WebMouseEvent>());
  }

  const mojom::blink::AIPageContentNode& ContentRootNode() {
    CHECK(last_content_);

    EXPECT_TRUE(last_content_->root_node);
    if (last_options_->mode !=
        mojom::blink::AIPageContentMode::kActionableElements) {
      return *last_content_->root_node;
    }

    EXPECT_EQ(last_content_->root_node->children_nodes.size(), 1u);
    const auto& html = *last_content_->root_node->children_nodes[0];

    EXPECT_EQ(html.children_nodes.size(), 1u);
    return *html.children_nodes[0];
  }

  const mojom::blink::AIPageContentNode* FindNodeByDomNodeId(
      const mojom::blink::AIPageContentNode& root,
      DOMNodeId dom_node_id) {
    Vector<const mojom::blink::AIPageContentNode*> stack;
    stack.push_back(&root);
    while (!stack.empty()) {
      const auto* node = stack.back();
      stack.pop_back();
      if (node->content_attributes &&
          node->content_attributes->dom_node_id.has_value() &&
          *node->content_attributes->dom_node_id == dom_node_id) {
        return node;
      }
      for (wtf_size_t i = node->children_nodes.size(); i > 0; --i) {
        stack.push_back(node->children_nodes[i - 1].get());
      }
    }
    return nullptr;
  }

  const mojom::blink::AIPageContentNode* FindNodeByDomNodeId(
      DOMNodeId dom_node_id) {
    return FindNodeByDomNodeId(ContentRootNode(), dom_node_id);
  }

  DOMNodeId GetDomNodeIdForSelector(String selector) {
    Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
    EXPECT_TRUE(document);
    if (!document) {
      return kInvalidDOMNodeId;
    }

    Element* element = document->QuerySelector(AtomicString(selector));
    EXPECT_TRUE(element) << "Couldn't find element with selector = "
                         << selector;
    if (!element) {
      return kInvalidDOMNodeId;
    }

    DOMNodeId dom_node_id = DOMNodeIds::IdForNode(element);
    EXPECT_GT(dom_node_id, kInvalidDOMNodeId);
    return dom_node_id;
  }

  const mojom::blink::AIPageContentNode* FindNodeBySelector(String selector) {
    const DOMNodeId dom_node_id = GetDomNodeIdForSelector(selector);
    if (dom_node_id == kInvalidDOMNodeId) {
      return nullptr;
    }
    return FindNodeByDomNodeId(dom_node_id);
  }

  void ExpectSelectorNotInApcOutput(String selector) {
    // Validate that the selector resolves in the live DOM and has a valid
    // DOMNodeId, then assert that APC output intentionally omitted it.
    const DOMNodeId dom_node_id = GetDomNodeIdForSelector(selector);
    ASSERT_GT(dom_node_id, kInvalidDOMNodeId);
    EXPECT_FALSE(FindNodeByDomNodeId(dom_node_id));
  }

  void CheckHitTestableButNotInteractive(
      const mojom::blink::AIPageContentNode& node) {
    CHECK(node.content_attributes->node_interaction_info);
    EXPECT_TRUE(node.content_attributes->node_interaction_info
                    ->document_scoped_z_order);
    EXPECT_TRUE(node.content_attributes->node_interaction_info
                    ->clickability_reasons.empty());
  }

  void CheckHitTestableAndInteractive(
      const mojom::blink::AIPageContentNode& node,
      base::span<const ClickabilityReason> expected_reasons) {
    CHECK(node.content_attributes->node_interaction_info);
    EXPECT_TRUE(node.content_attributes->node_interaction_info
                    ->document_scoped_z_order);
    EXPECT_THAT(
        node.content_attributes->node_interaction_info->clickability_reasons,
        testing::UnorderedElementsAreArray(expected_reasons));
  }

  const mojom::blink::AIPageContentPtr& Content() { return last_content_; }

 protected:
  const mojom::blink::AIPageContentOptionsPtr default_options_ =
      GetAIPageContentOptionsForTest();
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper helper_;

 private:
  static void UpdateWebSettings(WebSettings* settings) {
    settings->SetTextAreasAreResizable(true);
  }

  mojom::blink::AIPageContentPtr last_content_;
  mojom::blink::AIPageContentOptionsPtr last_options_;
};

TEST_F(AIPageContentAgentTest, Basic) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    div {"
      "      position: absolute;"
      "      top: -10px;"
      "      left: -20px;"
      "    }"
      "  </style>"
      "  <div>text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& attributes = *root.content_attributes;
  EXPECT_TRUE(attributes.dom_node_id.has_value());

  EXPECT_EQ(attributes.attribute_type,
            mojom::blink::AIPageContentAttributeType::kRoot);

  CheckGeometry(root, gfx::Rect(kWindowSize), gfx::Rect(kWindowSize));

  const auto& text_node = *ContentRootNode().children_nodes[0];
  CheckTextNode(text_node, "text");

  const auto& text_attributes = *text_node.content_attributes;
  ASSERT_TRUE(text_attributes.geometry);
  EXPECT_FALSE(text_attributes.node_interaction_info);
  EXPECT_EQ(text_attributes.geometry->outer_bounding_box.x(), -20);
  EXPECT_EQ(text_attributes.geometry->outer_bounding_box.y(), -10);
}

TEST_F(AIPageContentAgentTest, VisibleBoundingBoxClampsToVisualViewport) {
  // Keep this regression test pinned to the runtime-flagged clamp behavior.
  ScopedAIPageContentVisualViewportClampForTest enable_viewport_clamp(true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      background-color: cornflowerblue;"
      "      margin: 0;"
      "    }"
      "    #wideElement {"
      "      position: absolute;"
      "      top: 20px;"
      "      left: 0;"
      "      width: 800px;"
      "      height: 100px;"
      "      background-color: limegreen;"
      "    }"
      "    .corner {"
      "      position: fixed;"
      "      width: 100px;"
      "      height: 100px;"
      "      background-color: coral;"
      "    }"
      "    ::view-transition-group(*),"
      "    ::view-transition-new(*),"
      "    ::view-transition-old(*) {"
      "      animation-play-state: paused;"
      "    }"
      "    ::view-transition-old(*) {"
      "      display: none;"
      "    }"
      "    ::view-transition-new(*) {"
      "      animation-name: none;"
      "      opacity: 1;"
      "    }"
      "  </style>"
      "  <div class='corner'"
      "       style='top: 0; right: 0; view-transition-name: topright;'></div>"
      "  <div id='wideElement'></div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);

  // Establish a stable layout baseline before moving the visual viewport. This
  // keeps the test focused on viewport coordinate mapping rather than pending
  // layout or style work.
  view->UpdateAllLifecyclePhasesForTest();

  Page* page = document->GetPage();
  ASSERT_TRUE(page);

  // Simulate a visual viewport offset via browser controls. On mobile, the
  // top controls can partially hide/show to reclaim screen space; that shifts
  // the visual viewport origin without changing layout viewport coordinates.
  // View transitions create a view-transition root layer that is positioned
  // relative to the visual viewport, which is the same setup as the failing
  // web test.
  //
  // Simple mental model (not to scale):
  //
  // Layout viewport coordinates (used for layout):
  //   y=0  +----------------------+
  //        |  <div id=target>     |
  //        |  height=50           |
  //        +----------------------+
  //
  // Visual viewport (what is actually visible):
  //   y=0  +----------------------+
  //        |  (starts 20px lower) |
  //        |  so top 20px hidden  |
  //        +----------------------+
  //
  // The browser-controls adjustment is a renderer-side representation of that
  // shift. It should result in negative visual-viewport coordinates after
  // mapping, which we clamp.
  const int kVisualViewportOffset = 20;
  document->GetPage()->GetChromeClient().SetBrowserControlsState(
      kVisualViewportOffset, 0, /*shrinks_layout=*/true);

  ScriptState* script_state =
      ToScriptStateForMainWorld(helper_.LocalMainFrame()->GetFrame());
  ScriptState::Scope scope(script_state);
  ViewTransitionSupplement::startViewTransition(script_state, *document,
                                                IGNORE_EXCEPTION_FOR_TESTING);
  test::RunPendingTasks();
  auto* view_transitions = document->GetViewTransitionsIfExists();
  ASSERT_TRUE(view_transitions);
  ASSERT_TRUE(view_transitions->GetTransition());

  // Recompute layout and paint properties with the new visual viewport state
  // so the geometry mapping observes the updated visual-viewport transform.
  view->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  int min_visible_y = std::numeric_limits<int>::max();
  bool saw_geometry = false;
  auto visit_nodes = [&](auto& self,
                         const mojom::blink::AIPageContentNode* node) -> void {
    if (!node) {
      return;
    }
    if (node->content_attributes && node->content_attributes->geometry) {
      const auto& geometry = *node->content_attributes->geometry;
      if (!geometry.visible_bounding_box.IsEmpty()) {
        min_visible_y =
            std::min(min_visible_y, geometry.visible_bounding_box.y());
        saw_geometry = true;
      }
    }
    for (const auto& child : node->children_nodes) {
      self(self, child.get());
    }
  };
  visit_nodes(visit_nodes, Content()->root_node.get());
  ASSERT_TRUE(saw_geometry);
  EXPECT_EQ(min_visible_y, 0);
}

TEST_F(AIPageContentAgentTest,
       VisibleBoundingBoxClampUsesConsistentUnitsOnHighDPI) {
  // Keep this regression test pinned to the runtime-flagged clamp behavior.
  ScopedAIPageContentVisualViewportClampForTest enable_viewport_clamp(true);

  // This is a regression test for a subtle unit mismatch in
  // ComputeVisibleBoundingBox().
  //
  // Background:
  // - APC's visible_bounding_box is consumed by browser-side hit-testing
  //   (e.g. Actor TOCTOU validation) in device pixels (BlinkSpace).
  // - The visible-bounding-box calculation maps LayoutObject geometry using
  //   MapToVisualRectInAncestorSpace(), which produces values in the same
  //   coordinate space that the browser expects (BlinkSpace/device pixels).
  //
  // The geo-fixes branch introduced a clamp intended to normalize negative
  // coordinates that can occur when the visual viewport is offset relative to
  // the layout viewport (browser controls, pinch zoom). That clamp must use a
  // viewport rect in the *same* coordinate space as the mapped object rect.
  //
  // If the clamp instead uses unscaled CSS/layout pixels (DIPs), HighDPI pages
  // (device_scale_factor > 1) will have their geometry truncated by ~DSF. This
  // makes APC look DIP-bounded and causes browser-side hit-testing at scaled
  // points to miss.

  // Configure the test WebView to behave like a HighDPI display.
  //
  // Important: The widget's ScreenInfo must be set during widget creation, not
  // after initialization. Many coordinate conversions (including
  // DIPsToBlinkSpace) cache the screen info early, and updating it late won't
  // affect geometry computations.
  frame_test_helpers::WebViewHelper high_dpi_helper(base::BindRepeating(
      [](base::PassKey<WebLocalFrame> pass_key,
         CrossVariantMojoAssociatedRemote<
             mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
         CrossVariantMojoAssociatedReceiver<
             mojom::blink::FrameWidgetInterfaceBase> frame_widget,
         CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
             widget_host,
         CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
             widget,
         scoped_refptr<base::SingleThreadTaskRunner> task_runner,
         const viz::FrameSinkId& frame_sink_id, bool hidden,
         bool never_composited, bool is_for_child_local_root,
         bool is_for_nested_main_frame,
         bool is_for_scalable_page) -> frame_test_helpers::TestWebFrameWidget* {
        auto* test_web_frame_widget =
            MakeGarbageCollected<frame_test_helpers::TestWebFrameWidget>(
                std::move(pass_key), std::move(frame_widget_host),
                std::move(frame_widget), std::move(widget_host),
                std::move(widget), std::move(task_runner), frame_sink_id,
                hidden, never_composited, is_for_child_local_root,
                is_for_nested_main_frame, is_for_scalable_page);
        display::ScreenInfo screen_info;
        screen_info.device_scale_factor = 2.f;
        test_web_frame_widget->SetInitialScreenInfo(screen_info);
        return test_web_frame_widget;
      }));
  // Keep WebSettings consistent with the main fixture's setup. We can't reuse
  // AIPageContentAgentTest::UpdateWebSettings here because it's private to the
  // fixture base class.
  high_dpi_helper.InitializeWithSettings(
      [](WebSettings* settings) { settings->SetTextAreasAreResizable(true); });
  high_dpi_helper.LoadAhem();
  ASSERT_TRUE(high_dpi_helper.LocalMainFrame());

  // Use a small viewport size to make it easy to see clamping errors in the
  // resulting bounding boxes.
  //
  // Note: WebViewHelper::Resize() takes the widget size in *device pixels*.
  // With device_scale_factor=2, a 464x828 DIP viewport corresponds to a
  // 928x1656 device-pixel widget size.
  constexpr gfx::Size kDipViewportSize{464, 828};
  constexpr int kDeviceScaleFactor = 2;
  high_dpi_helper.Resize(
      gfx::Size(kDipViewportSize.width() * kDeviceScaleFactor,
                kDipViewportSize.height() * kDeviceScaleFactor));

  frame_test_helpers::LoadHTMLString(
      high_dpi_helper.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      margin: 0;"
      "      padding: 0;"
      "    }"
      "    #target {"
      "      position: absolute;"
      "      left: 0;"
      "      top: 0;"
      "      width: 100%;"
      "      height: 100%;"
      "      background: limegreen;"
      "    }"
      "    ::view-transition-group(*),"
      "    ::view-transition-new(*),"
      "    ::view-transition-old(*) {"
      "      animation-play-state: paused;"
      "    }"
      "    ::view-transition-old(*) {"
      "      display: none;"
      "    }"
      "    ::view-transition-new(*) {"
      "      animation-name: none;"
      "      opacity: 1;"
      "    }"
      "  </style>"
      "  <div id='target'></div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document =
      high_dpi_helper.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);

  // Establish a stable baseline before applying the visual viewport shift.
  view->UpdateAllLifecyclePhasesForTest();

  // Create a visual-viewport offset (same mechanism as the clamp test above).
  constexpr int kVisualViewportOffsetDip = 20;
  document->GetPage()->GetChromeClient().SetBrowserControlsState(
      kVisualViewportOffsetDip, 0, /*shrinks_layout=*/true);

  ScriptState* script_state =
      ToScriptStateForMainWorld(high_dpi_helper.LocalMainFrame()->GetFrame());
  ScriptState::Scope scope(script_state);
  ViewTransitionSupplement::startViewTransition(script_state, *document,
                                                IGNORE_EXCEPTION_FOR_TESTING);
  test::RunPendingTasks();

  // Recompute layout and paint properties so mapping sees the new viewport
  // transform.
  view->UpdateAllLifecyclePhasesForTest();

  // Extract APC using the HighDPI document. We intentionally don't use the
  // AIPageContentAgentTest fixture helpers here because those are wired to the
  // fixture's `helper_` WebView, not the HighDPI helper created above.
  mojom::blink::AIPageContentOptionsPtr options =
      AIPageContentAgentTest::GetAIPageContentOptionsForTest();
  options->mode = mojom::blink::AIPageContentMode::kActionableElements;
  auto* agent = AIPageContentAgent::GetOrCreateForTesting(*document);
  ASSERT_TRUE(agent);
  auto content = agent->GetAIPageContentInternal(*options);
  ASSERT_TRUE(content);
  ASSERT_TRUE(content->root_node);

  // We don't rely on a specific node ordering here. Instead, collect the
  // maximum extents over all visible_bounding_box values and verify they match
  // the device-pixel viewport size (BlinkSpace), not the DIP viewport size.
  int max_right = 0;
  int max_bottom = 0;
  bool saw_geometry = false;

  auto visit_nodes = [&](auto& self,
                         const mojom::blink::AIPageContentNode* node) -> void {
    if (!node) {
      return;
    }
    if (node->content_attributes && node->content_attributes->geometry) {
      const auto& geometry = *node->content_attributes->geometry;
      if (!geometry.visible_bounding_box.IsEmpty()) {
        saw_geometry = true;
        max_right = std::max(max_right, geometry.visible_bounding_box.right());
        max_bottom =
            std::max(max_bottom, geometry.visible_bounding_box.bottom());
      }
    }
    for (const auto& child : node->children_nodes) {
      self(self, child.get());
    }
  };
  visit_nodes(visit_nodes, content->root_node.get());

  ASSERT_TRUE(saw_geometry);

  // On HighDPI, the extents should be those of the layout viewport in device
  // pixels, which is LocalFrameView's layout size.
  //
  // Note: When browser controls are involved, the layout viewport height can be
  // reduced by an implementation-defined amount (it is *not* guaranteed to be
  // exactly kVisualViewportOffsetDip), so the expected extents come from
  // LocalFrameView's post-adjustment size rather than the window's.
  EXPECT_EQ(max_right, view->GetLayoutSize().width());
  EXPECT_EQ(max_bottom, view->GetLayoutSize().height());
  // So that the check does not only compare the code with itself: that size is
  // the window's in device pixels, less the browser controls, and not in DIPs.
  EXPECT_EQ(max_right, kDipViewportSize.width() * kDeviceScaleFactor);
  EXPECT_GT(max_bottom, kDipViewportSize.height());
}

// The clamp of visible bounding boxes to the viewport must be in the space the
// boxes are in: device pixels, which include the page zoom. If the viewport
// is taken in CSS pixels instead, zooming the page in shrinks it, and nodes at
// its right and bottom lose their geometry.
TEST_F(AIPageContentAgentTest, VisibleBoundingBoxClampAccountsForPageZoom) {
  ScopedAIPageContentVisualViewportClampForTest enable_viewport_clamp(true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0'>"
      "  <button id='corner' style='position: fixed; right: 0; bottom: 0;"
      "      width: 40px; height: 20px; margin: 0; border: 0; padding: 0'>"
      "  </button>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  LocalFrame* frame = helper_.LocalMainFrame()->GetFrame();
  frame->SetLayoutZoomFactor(2.0f);
  frame->View()->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  // The viewport is still the whole window, of which the page now lays out
  // half in each dimension.
  const auto& root = *Content()->root_node;
  ASSERT_TRUE(root.content_attributes->geometry);
  EXPECT_EQ(root.content_attributes->geometry->visible_bounding_box,
            gfx::Rect(kWindowSize));

  // The button is twice its CSS size, at the window's bottom right.
  const auto* corner = FindNodeBySelector("#corner");
  ASSERT_TRUE(corner);
  ASSERT_TRUE(corner->content_attributes->geometry);
  EXPECT_EQ(
      corner->content_attributes->geometry->visible_bounding_box,
      gfx::Rect(kWindowSize.width() - 80, kWindowSize.height() - 40, 80, 40));
  // It is hit-testable too: whether a node is hit-testable is found by
  // hit-testing the clamped viewport.
  ASSERT_TRUE(corner->content_attributes->node_interaction_info);
  EXPECT_TRUE(corner->content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());
}

TEST_F(AIPageContentAgentTest, Image) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    img {"
      "      position: absolute;"
      "      top: -10px;"
      "      left: -20px;"
      "      width: 30px;"
      "      height: 40px;"
      "    }"
      "  </style>"
      "  <img alt=missing></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementsByTagName(AtomicString("img"))
      ->item(0)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  auto& image_node = *root.children_nodes[0];
  CheckImageNode(image_node, "missing", KURL());
  CheckGeometry(image_node, gfx::Rect(-20, -10, 30, 40),
                gfx::Rect(0, 0, 10, 30));
  ASSERT_TRUE(image_node.content_attributes->image_info);
  ASSERT_TRUE(image_node.content_attributes->image_info->source_origin);
  EXPECT_TRUE(
      image_node.content_attributes->image_info->source_origin->IsOpaque());
}

TEST_F(AIPageContentAgentTest, ImageWithC2PAManifest) {
  // 1x1 JPEG containing an APP11 JUMBF C2PA manifest header.
  constexpr char kSmallC2paImage[] =
      "data:image/jpeg;base64,/9j/6wAeSlAAAQAAAAEAAAAUanVtYgAAAAxqdW1kYzJwYf/"
      "gABBKRklGAAEBAAABAAEAAP/"
      "bAEMAAwICAgICAwICAgMDAwMEBgQEBAQECAYGBQYJCAoKCQgJCQoMDwwKCw4LCQkNEQ0ODxA"
      "QERAKDBITEhATDxAQEP/"
      "bAEMBAwMDBAMECAQECBALCQsQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBA"
      "QEBAQEBAQEBAQEBAQEP/AABEIAAEAAQMBIgACEQEDEQH/"
      "xAAfAAABBQEBAQEBAQAAAAAAAAAAAQIDBAUGBwgJCgv/"
      "xAC1EAACAQMDAgQDBQUEBAAAAX0BAgMABBEFEiExQQYTUWEHInEUMoGRoQgjQrHBFVLR8CQz"
      "YnKCCQoWFxgZGiUmJygpKjQ1Njc4OTpDREVGR0hJSlNUVVZXWFlaY2RlZmdoaWpzdHV2d3h5"
      "eoOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna"
      "4eLj5OXm5+jp6vHy8/T19vf4+fr/"
      "xAAfAQADAQEBAQEBAQEBAAAAAAAAAQIDBAUGBwgJCgv/"
      "xAC1EQACAQIEBAMEBwUEBAABAncAAQIDEQQFITEGEkFRB2FxEyIygQgUQpGhscEJIzNS8BVi"
      "ctEKFiQ04SXxFxgZGiYnKCkqNTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4"
      "eXqCg4SFhoeIiYqSk5SVlpeYmZqio6Slpqeoqaqys7S1tre4ubrCw8TFxsfIycrS09TV1tfY"
      "2dri4+Tl5ufo6ery8/T19vf4+fr/2gAMAwEAAhEDEQA/AP7+KKKKAP/Z";

  constexpr char kSmallPngImage[] =
      "data:image/png;base64,"
      "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGA"
      "hKmMIQAAAABJRU5ErkJggg==";

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img alt='c2pa'></img>"
      "  <img alt='no-c2pa'></img>"
      "  <img alt='png'></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementsByTagName(AtomicString("img"))
      ->item(0)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallC2paImage));
  document.getElementsByTagName(AtomicString("img"))
      ->item(1)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));
  document.getElementsByTagName(AtomicString("img"))
      ->item(2)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallPngImage));

  test::RunPendingTasks();

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 5u);

  const auto& c2pa_image_node = *root.children_nodes[0];
  CheckImageNode(c2pa_image_node, "c2pa", KURL());
  ASSERT_TRUE(c2pa_image_node.content_attributes->image_info);
  EXPECT_EQ(c2pa_image_node.content_attributes->image_info->has_c2pa_manifest,
            true);

  CheckTextNode(*root.children_nodes[1], " ");

  const auto& non_c2pa_image_node = *root.children_nodes[2];
  CheckImageNode(non_c2pa_image_node, "no-c2pa", KURL());
  ASSERT_TRUE(non_c2pa_image_node.content_attributes->image_info);
  EXPECT_EQ(
      non_c2pa_image_node.content_attributes->image_info->has_c2pa_manifest,
      false);

  CheckTextNode(*root.children_nodes[3], " ");

  const auto& png_image_node = *root.children_nodes[4];
  CheckImageNode(png_image_node, "png", KURL());
  ASSERT_TRUE(png_image_node.content_attributes->image_info);
  EXPECT_FALSE(png_image_node.content_attributes->image_info->has_c2pa_manifest
                   .has_value());
}

TEST_F(AIPageContentAgentTest, ImageWithUrl) {
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("https://example.com/image.jpg"),
      test::CoreTestDataPath("white-1x1.png"), "image/png");

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img id='img' src='https://example.com/image.jpg' alt='hello alt "
      "text'></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  auto& image_node = *root.children_nodes[0];
  CheckImageNode(image_node, "hello alt text",
                 blink::KURL("https://example.com/image.jpg"));
  ASSERT_TRUE(image_node.content_attributes->image_info);
  EXPECT_FALSE(
      image_node.content_attributes->image_info->has_c2pa_manifest.has_value());
  ASSERT_TRUE(image_node.content_attributes->image_info->source_origin);
  EXPECT_EQ(
      image_node.content_attributes->image_info->source_origin->ToString(),
      "https://example.com");

  url_test_helpers::RegisterMockedURLUnregister(
      url_test_helpers::ToKURL("https://example.com/image.jpg"));
}

TEST_F(AIPageContentAgentTest, ImageWithAriaLabel) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img aria-label='hello'></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  auto& image_node = *root.children_nodes[0];
  EXPECT_EQ("hello", image_node.content_attributes->label);
}

TEST_F(AIPageContentAgentTest, ImageIsAdRelated) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img id='ads'></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  To<HTMLImageElement>(document.getElementById(AtomicString("ads")))
      ->SetIsAdRelated(AdProvenance{});

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  auto& image_node = *root.children_nodes[0];
  EXPECT_TRUE(image_node.content_attributes->is_ad_related);
}

TEST_F(AIPageContentAgentTest, ImageIsAdRelatedExcluded) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img id='ads'></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  To<HTMLImageElement>(document.getElementById(AtomicString("ads")))
      ->SetIsAdRelated(AdProvenance{});

  auto options = GetAIPageContentOptionsForTest();
  options->non_salient_content_config =
      mojom::blink::NonSalientContentConfig::New();
  options->non_salient_content_config->exclude_ad_related = true;
  GetAIPageContent(std::move(options));

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, ImageNoAltText) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      base::StringPrintf("<body>"
                         "  <style>"
                         "    div::before {"
                         "      content: url(%s);"
                         "    }"
                         "  </style>"
                         "  <div>text</div>"
                         "</body>",
                         kSmallImage),
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();
}

TEST_F(AIPageContentAgentTest, Video) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <video src='https://example.com/video.mp4'></video>"
      "  <video "
      "src='https://example.com/video.mp4?param1=value1&param2=value2'></video>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 3u);

  const auto& video1 = *root.children_nodes[0];
  EXPECT_EQ(video1.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kVideo);
  ASSERT_TRUE(video1.content_attributes->video_data);
  EXPECT_EQ(video1.content_attributes->video_data->url,
            blink::KURL("https://example.com/video.mp4"));
  ASSERT_TRUE(video1.content_attributes->video_data->source_origin);
  EXPECT_EQ(video1.content_attributes->video_data->source_origin->ToString(),
            "https://example.com");

  CheckTextNode(*root.children_nodes[1], " ");

  const auto& video2 = *root.children_nodes[2];
  EXPECT_EQ(video2.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kVideo);
  ASSERT_TRUE(video2.content_attributes->video_data);
  EXPECT_EQ(
      video2.content_attributes->video_data->url,
      blink::KURL("https://example.com/video.mp4?param1=value1&param2=value2"));
  ASSERT_TRUE(video2.content_attributes->video_data->source_origin);
  EXPECT_EQ(video2.content_attributes->video_data->source_origin->ToString(),
            "https://example.com");
}

TEST_F(AIPageContentAgentTest, Headings) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <h1>Heading 1</h1>"
      "  <h2>Heading 2</h2>"
      "  <h3>Heading 3</h3>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  const auto& heading1 = *root.children_nodes[0];
  CheckHeadingNode(heading1);
  ASSERT_EQ(heading1.children_nodes.size(), 1u);
  const auto& heading1_text_node = *heading1.children_nodes[0];
  CheckTextNode(heading1_text_node, "Heading 1");

  const auto& heading2 = *root.children_nodes[1];
  CheckHeadingNode(heading2);
  ASSERT_EQ(heading2.children_nodes.size(), 1u);
  const auto& heading2_text_node = *heading2.children_nodes[0];
  CheckTextNode(heading2_text_node, "Heading 2");

  const auto& heading3 = *root.children_nodes[2];
  CheckHeadingNode(heading3);
  ASSERT_EQ(heading3.children_nodes.size(), 1u);
  const auto& heading3_text_node = *heading3.children_nodes[0];
  CheckTextNode(heading3_text_node, "Heading 3");
}

TEST_F(AIPageContentAgentTest, Paragraph) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    p {"
      "      position: fixed;"
      "      top: -10px;"
      "      left: -20px;"
      "      width: 200px;"
      "      height: 40px;"
      "      margin: 0;"
      "    }"
      "  </style>"
      "  <p>text inside paragraph</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& paragraph = *root.children_nodes[0];
  CheckParagraphNode(paragraph);
  CheckGeometry(paragraph, gfx::Rect(-20, -10, 200, 40),
                gfx::Rect(0, 0, 180, 30));

  ASSERT_EQ(paragraph.children_nodes.size(), 1u);
  const auto& paragraph_text_node = *paragraph.children_nodes[0];
  CheckTextNode(paragraph_text_node, "text inside paragraph");
}

TEST_F(AIPageContentAgentTest, Lists) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <ul>"
      "    <li>Item 1</li>"
      "    <li>Item 2</li>"
      "  </ul>"
      "  <ol>"
      "    <li>Step 1</li>"
      "    <li>Step 2</li>"
      "  </ol>"
      "  <dl>"
      "    <dt>Detail 1 title</dt>"
      "    <dd>Detail 1 description</dd>"
      "    <dt>Detail 2 title</dt>"
      "    <dd>Detail 2 description</dd>"
      "  </dl>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  const auto& ul = *root.children_nodes[0];
  CheckUnorderedListNode(ul);
  ASSERT_EQ(ul.children_nodes.size(), 2u);
  CheckListItemWithText(*ul.children_nodes[0], "Item 1");
  CheckListItemWithText(*ul.children_nodes[1], "Item 2");

  const auto& ol = *root.children_nodes[1];
  CheckOrderedListNode(ol);
  ASSERT_EQ(ol.children_nodes.size(), 2u);
  CheckListItemWithText(*ol.children_nodes[0], "Step 1");
  CheckListItemWithText(*ol.children_nodes[1], "Step 2");

  const auto& dl = *root.children_nodes[2];
  CheckUnorderedListNode(dl);
  ASSERT_EQ(dl.children_nodes.size(), 4u);
  CheckListItemWithText(*dl.children_nodes[0], "Detail 1 title");
  CheckListItemWithText(*dl.children_nodes[1], "Detail 1 description");
  CheckListItemWithText(*dl.children_nodes[2], "Detail 2 title");
  CheckListItemWithText(*dl.children_nodes[3], "Detail 2 description");
}

TEST_F(AIPageContentAgentTest, IFrameWithContent) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe src='about:blank'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* iframe_element =
      To<HTMLIFrameElement>(helper_.LocalMainFrame()
                                ->GetFrame()
                                ->GetDocument()
                                ->getElementsByTagName(AtomicString("iframe"))
                                ->item(0));
  ASSERT_TRUE(iframe_element);

  // Access the iframe's document and set some content
  auto* iframe_doc = iframe_element->contentDocument();
  ASSERT_TRUE(iframe_doc);

  iframe_doc->body()->SetInnerHTMLWithoutTrustedTypes(
      "<body>inside iframe</body>");

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe = *root.children_nodes[0];
  const auto& iframe_attributes = *iframe.content_attributes;

  EXPECT_EQ(iframe_attributes.attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_FALSE(iframe_attributes.is_ad_related);

  const auto& iframe_root = *iframe.children_nodes[0];
  CheckTextNode(*iframe_root.children_nodes[0], "inside iframe");
}

TEST_F(AIPageContentAgentTest, IFrameAds) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe src='about:blank'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* iframe_element =
      To<HTMLIFrameElement>(helper_.LocalMainFrame()
                                ->GetFrame()
                                ->GetDocument()
                                ->getElementsByTagName(AtomicString("iframe"))
                                ->item(0));
  ASSERT_TRUE(iframe_element);

  // Mark iframe's ad evidence.
  blink::FrameAdEvidence ad_evidence;
  ad_evidence.set_created_by_ad_script(
      blink::mojom::FrameCreationStackEvidence::kCreatedByAdScript);
  ad_evidence.set_is_complete();
  To<LocalFrame>(iframe_element->ContentFrame())->SetAdEvidence(ad_evidence);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe = *root.children_nodes[0];
  const auto& iframe_attributes = *iframe.content_attributes;

  EXPECT_EQ(iframe_attributes.attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_TRUE(iframe_attributes.is_ad_related);
}

TEST_F(AIPageContentAgentTest, IFrameAdsExcluded) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe src='about:blank'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* iframe_element =
      To<HTMLIFrameElement>(helper_.LocalMainFrame()
                                ->GetFrame()
                                ->GetDocument()
                                ->getElementsByTagName(AtomicString("iframe"))
                                ->item(0));
  ASSERT_TRUE(iframe_element);

  // Mark iframe's ad evidence.
  blink::FrameAdEvidence ad_evidence;
  ad_evidence.set_created_by_ad_script(
      blink::mojom::FrameCreationStackEvidence::kCreatedByAdScript);
  ad_evidence.set_is_complete();
  To<LocalFrame>(iframe_element->ContentFrame())->SetAdEvidence(ad_evidence);

  auto options = GetAIPageContentOptionsForTest();
  options->non_salient_content_config =
      mojom::blink::NonSalientContentConfig::New();
  options->non_salient_content_config->exclude_ad_related = true;
  GetAIPageContent(std::move(options));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, RootFrameAdExcluded) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe src='about:blank'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* iframe_element =
      To<HTMLIFrameElement>(helper_.LocalMainFrame()
                                ->GetFrame()
                                ->GetDocument()
                                ->getElementsByTagName(AtomicString("iframe"))
                                ->item(0));
  ASSERT_TRUE(iframe_element);

  // Mark iframe's ad evidence.
  blink::FrameAdEvidence ad_evidence;
  ad_evidence.set_created_by_ad_script(
      blink::mojom::FrameCreationStackEvidence::kCreatedByAdScript);
  ad_evidence.set_is_complete();
  auto* child_frame = To<LocalFrame>(iframe_element->ContentFrame());
  child_frame->SetAdEvidence(ad_evidence);
  ASSERT_TRUE(child_frame->IsAdFrame());

  auto* agent =
      AIPageContentAgent::GetOrCreateForTesting(*child_frame->GetDocument());
  ASSERT_TRUE(agent);

  auto options = GetAIPageContentOptionsForTest();
  options->non_salient_content_config =
      mojom::blink::NonSalientContentConfig::New();
  options->non_salient_content_config->exclude_ad_related = true;
  auto content = agent->GetAIPageContentInternal(*options);

  // The entire content should be null because the frame is an ad.
  ASSERT_FALSE(content);
}

TEST_F(AIPageContentAgentTest, CrossSiteIframeIncluded) {
  KURL main_url = url_test_helpers::ToKURL("http://example.com/main.html");
  KURL cross_origin_url =
      url_test_helpers::ToKURL("http://www.example.com/frame.html");
  KURL cross_site_url =
      url_test_helpers::ToKURL("http://altostrat.com/frame_another.html");

  // Mock the cross origin, same-site iframe's content.
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString("http://www.example.com/"), test::CoreTestDataPath(),
      WebString("frame.html"));

  // Mock the cross-site iframe's content.
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString("http://altostrat.com/"), test::CoreTestDataPath(),
      WebString("frame_another.html"));

  // Load the main page which contains the same-site iframe and the cross-origin
  // iframe.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<iframe src='http://www.example.com/frame.html'></iframe>"
      "<iframe src='http://altostrat.com/frame_another.html'></iframe>"
      "</body>",
      main_url);

  // Let the iframe load.
  test::RunPendingTasks();

  auto options = GetAIPageContentOptionsForTest();

  options->include_same_site_only = false;
  GetAIPageContent(std::move(options));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  // Both nodes should be present.
  const auto& same_site_iframe_node = *root.children_nodes[0];
  const auto& cross_site_iframe_node = *root.children_nodes[1];
  CheckIframeNode(same_site_iframe_node);
  CheckIframeNode(cross_site_iframe_node);

  // The contents of both nodes should be present as well.
  ASSERT_EQ(same_site_iframe_node.children_nodes.size(), 1u);
  ASSERT_EQ(cross_site_iframe_node.children_nodes.size(), 1u);

  const auto& same_site_iframe_root = *same_site_iframe_node.children_nodes[0];
  const auto& cross_site_iframe_root =
      *cross_site_iframe_node.children_nodes[0];

  CheckRootNode(same_site_iframe_root);
  CheckRootNode(cross_site_iframe_root);
  ASSERT_EQ(same_site_iframe_root.children_nodes.size(), 1u);
  ASSERT_EQ(cross_site_iframe_root.children_nodes.size(), 1u);

  CheckTextNode(*same_site_iframe_root.children_nodes[0], "I am an iframe");
  CheckTextNode(*cross_site_iframe_root.children_nodes[0],
                "I am another iframe");
}

TEST_F(AIPageContentAgentTest, CrossSiteIframeExcluded) {
  KURL main_url = url_test_helpers::ToKURL("http://example.com/main.html");
  KURL cross_origin_url =
      url_test_helpers::ToKURL("http://www.example.com/frame.html");
  KURL cross_site_url =
      url_test_helpers::ToKURL("http://altostrat.com/frame_another.html");

  // Mock the cross origin, same-site iframe's content.
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString("http://www.example.com/"), test::CoreTestDataPath(),
      WebString("frame.html"));

  // Mock the cross-site iframe's content.
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString("http://altostrat.com/"), test::CoreTestDataPath(),
      WebString("frame_another.html"));

  // Load the main page which contains the same-site iframe and the cross-origin
  // iframe.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<iframe src='http://www.example.com/frame.html'></iframe>"
      "<iframe src='http://altostrat.com/frame_another.html'></iframe>"
      "</body>",
      main_url);

  // Let the iframe load.
  test::RunPendingTasks();

  auto options = GetAIPageContentOptionsForTest();

  options->include_same_site_only = true;
  GetAIPageContent(std::move(options));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  // Both nodes should be present.
  const auto& same_site_iframe_node = *root.children_nodes[0];
  const auto& cross_site_iframe_node = *root.children_nodes[1];
  CheckIframeNode(same_site_iframe_node);
  CheckIframeNode(cross_site_iframe_node);

  // Only the contents of the same-site iframe should be present.
  ASSERT_EQ(same_site_iframe_node.children_nodes.size(), 1u);
  ASSERT_TRUE(cross_site_iframe_node.children_nodes.empty());
  ASSERT_EQ(cross_site_iframe_node.content_attributes->iframe_data->content
                ->get_redacted_frame_metadata()
                ->reason,
            blink::mojom::RedactedFrameMetadata_Reason::kCrossSite);

  const auto& same_site_iframe_root = *same_site_iframe_node.children_nodes[0];

  CheckRootNode(same_site_iframe_root);
  ASSERT_EQ(same_site_iframe_root.children_nodes.size(), 1u);

  CheckTextNode(*same_site_iframe_root.children_nodes[0], "I am an iframe");
}

TEST_F(AIPageContentAgentTest, NoLayoutElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div style='display: none;'>Hidden Content</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(root.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, VisibilityHidden) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div style='visibility: hidden;'>Hidden Content</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(root.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, TextSize) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <h1>Extra large text</h1>"
      "  <h2>Large text</h2>"
      "  <p>Regular text</p>"
      "  <h6>Small text</h6>"
      "  <p style='font-size: 0.25em;'>Extra small text</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 5u);

  const auto& xl_text = *root.children_nodes[0];
  CheckHeadingNode(xl_text);
  CheckTextNode(*xl_text.children_nodes[0], "Extra large text");
  CheckTextSize(*xl_text.children_nodes[0],
                mojom::blink::AIPageContentTextSize::kXL);

  const auto& l_text = *root.children_nodes[1];
  CheckHeadingNode(l_text);
  CheckTextNode(*l_text.children_nodes[0], "Large text");
  CheckTextSize(*l_text.children_nodes[0],
                mojom::blink::AIPageContentTextSize::kL);

  const auto& m_text = *root.children_nodes[2];
  CheckParagraphNode(m_text);
  CheckTextNode(*m_text.children_nodes[0], "Regular text");
  CheckTextSize(*m_text.children_nodes[0],
                mojom::blink::AIPageContentTextSize::kM);

  const auto& s_text = *root.children_nodes[3];
  CheckHeadingNode(s_text);
  CheckTextNode(*s_text.children_nodes[0], "Small text");
  CheckTextSize(*s_text.children_nodes[0],
                mojom::blink::AIPageContentTextSize::kS);

  const auto& xs_text = *root.children_nodes[4];
  CheckParagraphNode(xs_text);
  CheckTextNode(*xs_text.children_nodes[0], "Extra small text");
  CheckTextSize(*xs_text.children_nodes[0],
                mojom::blink::AIPageContentTextSize::kXS);
}

TEST_F(AIPageContentAgentTest, TextEmphasis) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<p>Regular text"
      "<b>Bolded text</b>"
      "<i>Italicized text</i>"
      "<u>Underlined text</u>"
      "<sub>Subscript text</sub>"
      "<sup>Superscript text</sup>"
      "<em>Emphasized text</em>"
      "<strong>Strong text</strong>"
      "</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& paragraph = *root.children_nodes[0];
  CheckParagraphNode(paragraph);
  ASSERT_EQ(paragraph.children_nodes.size(), 8u);

  const auto& regular_text = *paragraph.children_nodes[0];
  CheckTextNode(regular_text, "Regular text");
  CheckTextEmphasis(regular_text, false);

  const auto& bolded_text = *paragraph.children_nodes[1];
  CheckTextNode(bolded_text, "Bolded text");
  CheckTextEmphasis(bolded_text, true);

  const auto& italicized_text = *paragraph.children_nodes[2];
  CheckTextNode(italicized_text, "Italicized text");
  CheckTextEmphasis(italicized_text, true);

  const auto& underlined_text = *paragraph.children_nodes[3];
  CheckTextNode(underlined_text, "Underlined text");
  CheckTextEmphasis(underlined_text, true);

  const auto& subscript_text = *paragraph.children_nodes[4];
  CheckTextNode(subscript_text, "Subscript text");
  CheckTextEmphasis(subscript_text, true);

  const auto& superscript_text = *paragraph.children_nodes[5];
  CheckTextNode(superscript_text, "Superscript text");
  CheckTextEmphasis(superscript_text, true);

  const auto& emphasized_text = *paragraph.children_nodes[6];
  CheckTextNode(emphasized_text, "Emphasized text");
  CheckTextEmphasis(emphasized_text, true);

  const auto& strong_text = *paragraph.children_nodes[7];
  CheckTextNode(strong_text, "Strong text");
  CheckTextEmphasis(strong_text, true);
}

TEST_F(AIPageContentAgentTest, TextEmphasisOnlyAppliedOnHover) {
  ScopedCompositeHoverStyleForTest composite_hover_style(true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <style>span:hover { text-decoration: underline; }</style>
          <p><span>Text</span></p>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& paragraph = *root.children_nodes[0];
  CheckParagraphNode(paragraph);
  ASSERT_EQ(paragraph.children_nodes.size(), 1u);

  // The underline that the <span> only applies once it is hovered isn't
  // emphasis until then.
  const auto& text = *paragraph.children_nodes[0];
  CheckTextNode(text, "Text");
  CheckTextEmphasis(text, false);
}

TEST_F(AIPageContentAgentTest, TextColor) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<p>Regular text</p>"
      "<p style='color: red'>Red text</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& paragraph = *root.children_nodes[0];
  CheckParagraphNode(paragraph);
  ASSERT_EQ(paragraph.children_nodes.size(), 1u);

  const auto& regular_text = *paragraph.children_nodes[0];
  CheckTextNode(regular_text, "Regular text");
  CheckTextColor(regular_text, Color(0, 0, 0).Rgb());

  const auto& red_paragraph = *root.children_nodes[1];
  CheckParagraphNode(paragraph);
  ASSERT_EQ(paragraph.children_nodes.size(), 1u);

  const auto& bolded_text = *red_paragraph.children_nodes[0];
  CheckTextNode(bolded_text, "Red text");
  CheckTextColor(bolded_text, Color(255, 0, 0).Rgb());
}

TEST_F(AIPageContentAgentTest, Table) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <table>"
      "    <caption>Table caption</caption>"
      "    <thead>"
      "      <th colspan='2'>Header</th>"
      "    </thead>"
      "    <tr>"
      "      <td>Row 1 Column 1</td>"
      "      <td>Row 1 Column 2</td>"
      "    </tr>"
      "    <tr>"
      "      <td>Row 2 Column 1</td>"
      "      <td>Row 2 Column 2</td>"
      "    </tr>"
      "    <tfoot>"
      "      <td>Footer 1</td>"
      "      <td>Footer 2</td>"
      "    </tfoot>"
      "  </table>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& table = *root.children_nodes[0];
  CheckTableNode(table, "Table caption");
  ASSERT_EQ(table.children_nodes.size(), 5u);

  const auto& caption = *table.children_nodes[0];
  CheckLabelWithText(caption, "Table caption");

  const auto& header1 = *table.children_nodes[1];
  CheckTableRowNode(header1, mojom::blink::AIPageContentTableRowType::kHeader);
  ASSERT_EQ(header1.children_nodes.size(), 1u);

  const auto& header1_cell1 = *header1.children_nodes[0];
  CheckTableCellNode(header1_cell1);
  CheckTextNode(*header1_cell1.children_nodes[0], "Header");

  const auto& row1 = *table.children_nodes[2];
  CheckTableRowNode(row1, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row1.children_nodes.size(), 2u);

  const auto& row1_cell1 = *row1.children_nodes[0];
  CheckTableCellNode(row1_cell1);
  CheckTextNode(*row1_cell1.children_nodes[0], "Row 1 Column 1");

  const auto& row1_cell2 = *row1.children_nodes[1];
  CheckTableCellNode(row1_cell2);
  CheckTextNode(*row1_cell2.children_nodes[0], "Row 1 Column 2");

  const auto& row2 = *table.children_nodes[3];
  CheckTableRowNode(row2, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row2.children_nodes.size(), 2u);

  const auto& row2_cell1 = *row2.children_nodes[0];
  CheckTableCellNode(row2_cell1);
  CheckTextNode(*row2_cell1.children_nodes[0], "Row 2 Column 1");

  const auto& row2_cell2 = *row2.children_nodes[1];
  CheckTableCellNode(row2_cell2);
  CheckTextNode(*row2_cell2.children_nodes[0], "Row 2 Column 2");

  const auto& footer = *table.children_nodes[4];
  CheckTableRowNode(footer, mojom::blink::AIPageContentTableRowType::kFooter);
  ASSERT_EQ(footer.children_nodes.size(), 2u);

  const auto& footer_cell1 = *footer.children_nodes[0];
  CheckTableCellNode(footer_cell1);
  CheckTextNode(*footer_cell1.children_nodes[0], "Footer 1");

  const auto& footer_cell2 = *footer.children_nodes[1];
  CheckTableCellNode(footer_cell2);
  CheckTextNode(*footer_cell2.children_nodes[0], "Footer 2");
}

TEST_F(AIPageContentAgentTest, TableMadeWithCss) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "    <style>"
      "        .table {"
      "            display: table;"
      "            border-collapse: collapse;"
      "            width: 100%;"
      "        }"
      "        .row {"
      "            display: table-row;"
      "        }"
      "        .cell {"
      "            display: table-cell;"
      "            border: 1px solid #000;"
      "            padding: 8px;"
      "            text-align: center;"
      "        }"
      "        .header {"
      "            background-color: #f4f4f4;"
      "            font-weight: bold;"
      "        }"
      "    </style>"
      "    <div class='table'>"
      //       Header Rows
      "        <div class='row header'>"
      "            <div class='cell' colspan='2'>Personal Info</div>"
      "            <div class='cell' colspan='2'>Contact Info</div>"
      "        </div>"
      "        <div class='row header'>"
      "            <div class='cell'>Name</div>"
      "            <div class='cell'>Age</div>"
      "            <div class='cell'>Email</div>"
      "            <div class='cell'>Phone</div>"
      "        </div>"
      //       Body Rows
      "        <div class='row'>"
      "            <div class='cell'>John Doe</div>"
      "            <div class='cell'>30</div>"
      "            <div class='cell'>john.doe@example.com</div>"
      "            <div class='cell'>123-456-7890</div>"
      "        </div>"
      "        <div class='row'>"
      "            <div class='cell'>Jane Smith</div>"
      "            <div class='cell'>28</div>"
      "            <div class='cell'>jane.smith@example.com</div>"
      "            <div class='cell'>987-654-3210</div>"
      "        </div>"
      "    </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& table = *root.children_nodes[0];
  CheckTableNode(table);
  ASSERT_EQ(table.children_nodes.size(), 4u);

  const auto& row1 = *table.children_nodes[0];
  CheckTableRowNode(row1, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row1.children_nodes.size(), 2u);

  const auto& row1_cell1 = *row1.children_nodes[0];
  CheckTableCellNode(row1_cell1);
  CheckTextNode(*row1_cell1.children_nodes[0], "Personal Info");

  const auto& row1_cell2 = *row1.children_nodes[1];
  CheckTableCellNode(row1_cell2);
  CheckTextNode(*row1_cell2.children_nodes[0], "Contact Info");

  const auto& row2 = *table.children_nodes[1];
  CheckTableRowNode(row2, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row2.children_nodes.size(), 4u);

  const auto& row2_cell1 = *row2.children_nodes[0];
  CheckTableCellNode(row2_cell1);
  CheckTextNode(*row2_cell1.children_nodes[0], "Name");

  const auto& row2_cell2 = *row2.children_nodes[1];
  CheckTableCellNode(row2_cell2);
  CheckTextNode(*row2_cell2.children_nodes[0], "Age");

  const auto& row2_cell3 = *row2.children_nodes[2];
  CheckTableCellNode(row2_cell3);
  CheckTextNode(*row2_cell3.children_nodes[0], "Email");

  const auto& row2_cell4 = *row2.children_nodes[3];
  CheckTableCellNode(row2_cell4);
  CheckTextNode(*row2_cell4.children_nodes[0], "Phone");

  const auto& row3 = *table.children_nodes[2];
  CheckTableRowNode(row3, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row3.children_nodes.size(), 4u);

  const auto& row3_cell1 = *row3.children_nodes[0];
  CheckTableCellNode(row3_cell1);
  CheckTextNode(*row3_cell1.children_nodes[0], "John Doe");

  const auto& row3_cell2 = *row3.children_nodes[1];
  CheckTableCellNode(row3_cell2);
  CheckTextNode(*row3_cell2.children_nodes[0], "30");

  const auto& row3_cell3 = *row3.children_nodes[2];
  CheckTableCellNode(row3_cell3);
  CheckTextNode(*row3_cell3.children_nodes[0], "john.doe@example.com");

  const auto& row3_cell4 = *row3.children_nodes[3];
  CheckTableCellNode(row3_cell4);
  CheckTextNode(*row3_cell4.children_nodes[0], "123-456-7890");

  const auto& row4 = *table.children_nodes[3];
  CheckTableRowNode(row4, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row4.children_nodes.size(), 4u);

  const auto& row4_cell1 = *row4.children_nodes[0];
  CheckTableCellNode(row4_cell1);
  CheckTextNode(*row4_cell1.children_nodes[0], "Jane Smith");

  const auto& row4_cell2 = *row4.children_nodes[1];
  CheckTableCellNode(row4_cell2);
  CheckTextNode(*row4_cell2.children_nodes[0], "28");

  const auto& row4_cell3 = *row4.children_nodes[2];
  CheckTableCellNode(row4_cell3);
  CheckTextNode(*row4_cell3.children_nodes[0], "jane.smith@example.com");

  const auto& row4_cell4 = *row4.children_nodes[3];
  CheckTableCellNode(row4_cell4);
  CheckTextNode(*row4_cell4.children_nodes[0], "987-654-3210");
}

TEST_F(AIPageContentAgentTest, FigureCaptionDisplayAsTableCaption) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <figure style='display:table'>
            <figcaption style='display:table-caption'>
              <a href='https://www.youtube.com/'>Youtube</a>
            </figcaption>
          </figure>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& figure = *root.children_nodes.at(0);
  ASSERT_TRUE(figure.content_attributes->node_interaction_info);
  EXPECT_EQ(figure.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kTable);

  ASSERT_EQ(figure.children_nodes.size(), 1u);
  const auto& fig_caption = *figure.children_nodes.at(0);
  ASSERT_TRUE(fig_caption.content_attributes->node_interaction_info);
  EXPECT_EQ(fig_caption.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kLabel);

  ASSERT_EQ(fig_caption.children_nodes.size(), 1u);
  const auto& anchor = *fig_caption.children_nodes.at(0);
  CheckAnchorNode(anchor, blink::KURL("https://www.youtube.com/"), {});
}

TEST_F(AIPageContentAgentTest, LandmarkSections) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <header>Header</header>"
      "  <nav>Navigation</nav>"
      "  <search>Search</search>"
      "  <main>Main content</main>"
      "  <article>Article</article>"
      "  <section>Section</section>"
      "  <aside>Aside</aside>"
      "  <footer>Footer</footer>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 8u);

  const auto& header = *root.children_nodes[0];
  CheckContainerNode(header);
  CheckAnnotatedRole(header, mojom::blink::AIPageContentAnnotatedRole::kHeader);
  CheckTextNode(*header.children_nodes[0], "Header");

  const auto& nav = *root.children_nodes[1];
  CheckContainerNode(nav);
  CheckAnnotatedRole(nav, mojom::blink::AIPageContentAnnotatedRole::kNav);
  CheckTextNode(*nav.children_nodes[0], "Navigation");

  const auto& search = *root.children_nodes[2];
  CheckContainerNode(search);
  CheckAnnotatedRole(search, mojom::blink::AIPageContentAnnotatedRole::kSearch);
  CheckTextNode(*search.children_nodes[0], "Search");

  const auto& main = *root.children_nodes[3];
  CheckContainerNode(main);
  CheckAnnotatedRole(main, mojom::blink::AIPageContentAnnotatedRole::kMain);
  CheckTextNode(*main.children_nodes[0], "Main content");

  const auto& article = *root.children_nodes[4];
  CheckContainerNode(article);
  CheckAnnotatedRole(article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);
  CheckTextNode(*article.children_nodes[0], "Article");

  const auto& section = *root.children_nodes[5];
  CheckContainerNode(section);
  CheckAnnotatedRole(section,
                     mojom::blink::AIPageContentAnnotatedRole::kSection);
  CheckTextNode(*section.children_nodes[0], "Section");

  const auto& aside = *root.children_nodes[6];
  CheckContainerNode(aside);
  CheckAnnotatedRole(aside, mojom::blink::AIPageContentAnnotatedRole::kAside);
  CheckTextNode(*aside.children_nodes[0], "Aside");

  const auto& footer = *root.children_nodes[7];
  CheckContainerNode(footer);
  CheckAnnotatedRole(footer, mojom::blink::AIPageContentAnnotatedRole::kFooter);
  CheckTextNode(*footer.children_nodes[0], "Footer");
}

TEST_F(AIPageContentAgentTest, LandmarkSectionsWithAriaRoles) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div role='banner'>Header</div>"
      "  <div role='navigation'>Navigation</div>"
      "  <div role='search'>Search</div>"
      "  <div role='main'>Main content</div>"
      "  <div role='article'>Article</div>"
      "  <div role='region'>Section</div>"
      "  <div role='complementary'>Aside</div>"
      "  <div role='contentinfo'>Footer</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 8u);

  const auto& header = *root.children_nodes[0];
  CheckContainerNode(header);
  CheckAnnotatedRole(header, mojom::blink::AIPageContentAnnotatedRole::kHeader);
  CheckTextNode(*header.children_nodes[0], "Header");

  const auto& nav = *root.children_nodes[1];
  CheckContainerNode(nav);
  CheckAnnotatedRole(nav, mojom::blink::AIPageContentAnnotatedRole::kNav);
  CheckTextNode(*nav.children_nodes[0], "Navigation");

  const auto& search = *root.children_nodes[2];
  CheckContainerNode(search);
  CheckAnnotatedRole(search, mojom::blink::AIPageContentAnnotatedRole::kSearch);
  CheckTextNode(*search.children_nodes[0], "Search");

  const auto& main = *root.children_nodes[3];
  CheckContainerNode(main);
  CheckAnnotatedRole(main, mojom::blink::AIPageContentAnnotatedRole::kMain);
  CheckTextNode(*main.children_nodes[0], "Main content");

  const auto& article = *root.children_nodes[4];
  CheckContainerNode(article);
  CheckAnnotatedRole(article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);
  CheckTextNode(*article.children_nodes[0], "Article");

  const auto& section = *root.children_nodes[5];
  CheckContainerNode(section);
  CheckAnnotatedRole(section,
                     mojom::blink::AIPageContentAnnotatedRole::kSection);
  CheckTextNode(*section.children_nodes[0], "Section");

  const auto& aside = *root.children_nodes[6];
  CheckContainerNode(aside);
  CheckAnnotatedRole(aside, mojom::blink::AIPageContentAnnotatedRole::kAside);
  CheckTextNode(*aside.children_nodes[0], "Aside");

  const auto& footer = *root.children_nodes[7];
  CheckContainerNode(footer);
  CheckAnnotatedRole(footer, mojom::blink::AIPageContentAnnotatedRole::kFooter);
  CheckTextNode(*footer.children_nodes[0], "Footer");
}

TEST_F(AIPageContentAgentTest, LandmarkSectionsWithUppercaseAriaRoles) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='banner' role='BANNER'>Header</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // ARIA role tokens are ASCII case-insensitive; APC should still annotate the
  // landmark role even if authors use uppercase role names.
  GetAIPageContent();

  const auto* banner = FindNodeBySelector("#banner");
  ASSERT_TRUE(banner);
  CheckAnnotatedRoles(*banner,
                      {mojom::blink::AIPageContentAnnotatedRole::kHeader});
}

TEST_F(AIPageContentAgentTest, RootScroller) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style='margin: 0px;'>
          <div style='width: 200vw; height: 300vh; background: grey;'></div>
          <script>
            document.scrollingElement.scrollTop=100;
            document.scrollingElement.scrollLeft=200;
           </script>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_TRUE(root.content_attributes->node_interaction_info);
  ASSERT_TRUE(root.content_attributes->node_interaction_info->scroller_info);

  const auto& root_scroller =
      *root.content_attributes->node_interaction_info->scroller_info;
  EXPECT_EQ(root_scroller.scrolling_bounds.width(), 2 * kWindowSize.width());
  EXPECT_EQ(root_scroller.scrolling_bounds.height(), 3 * kWindowSize.height());

  EXPECT_EQ(root_scroller.visible_area,
            gfx::Rect(200, 100, kWindowSize.width(), kWindowSize.height()));
}

class AIPageContentAgentTestWithSubScroller
    : public AIPageContentAgentTest,
      public testing::WithParamInterface<std::string> {};

TEST_P(AIPageContentAgentTestWithSubScroller, Overflow) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      base::StringPrintf(
          R"HTML(
          <body style='margin: 0px;'>
            <style>
             #scroller {
               overflow:%s; width: 100vw; height:100vh;
               position:relative; top: 30px; left:50px;
             }
            </style>
            <div id='scroller'>
             <div style='width: 200vw; height: 300vh; background: grey;'></div>
            </div>
            <script>
              let scroller = document.getElementById('scroller');
              scroller.scrollTop=100;
              scroller.scrollLeft=200;
             </script>
          </body>
          )HTML",
          GetParam()),
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_TRUE(root.content_attributes->node_interaction_info);
  ASSERT_TRUE(root.content_attributes->node_interaction_info->scroller_info);

  const auto& root_scroller =
      *root.content_attributes->node_interaction_info->scroller_info;
  EXPECT_EQ(root_scroller.scrolling_bounds.width(), kWindowSize.width() + 50);
  EXPECT_EQ(root_scroller.scrolling_bounds.height(), kWindowSize.height() + 30);
  EXPECT_EQ(root_scroller.visible_area, gfx::Rect(kWindowSize));

  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& child = *root.children_nodes.at(0);
  ASSERT_TRUE(child.content_attributes->node_interaction_info);
  ASSERT_TRUE(child.content_attributes->node_interaction_info->scroller_info);

  const auto& sub_scroller =
      *child.content_attributes->node_interaction_info->scroller_info;
  EXPECT_EQ(sub_scroller.scrolling_bounds.width(), 2 * kWindowSize.width());
  EXPECT_EQ(sub_scroller.scrolling_bounds.height(), 3 * kWindowSize.height());

  EXPECT_EQ(sub_scroller.visible_area,
            gfx::Rect(200, 100, kWindowSize.width(), kWindowSize.height()));

  bool user_scrollable = GetParam() != "hidden";
  EXPECT_EQ(sub_scroller.user_scrollable_horizontal, user_scrollable);
  EXPECT_EQ(sub_scroller.user_scrollable_vertical, user_scrollable);
}

INSTANTIATE_TEST_SUITE_P(AIPageContentAgentTestWithSubScroller,
                         AIPageContentAgentTestWithSubScroller,
                         ::testing::Values("auto", "scroll", "hidden"));

TEST_F(AIPageContentAgentTest, OverflowVisible) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style='margin: 0px;'>
        <style>
         #scroller {
           overflow:visible; width: 100vw; height:100vh;
           position:relative; top: 30px; left:50px;
         }
        </style>
        <div id='scroller'>
         <div style='width: 200vw; height: 300vh; background: grey;'></div>
        </div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_TRUE(root.content_attributes->node_interaction_info);
  ASSERT_TRUE(root.content_attributes->node_interaction_info->scroller_info);

  const auto& root_scroller =
      *root.content_attributes->node_interaction_info->scroller_info;
  EXPECT_EQ(root_scroller.scrolling_bounds.width(),
            kWindowSize.width() * 2 + 50);
  EXPECT_EQ(root_scroller.scrolling_bounds.height(),
            kWindowSize.height() * 3 + 30);
  EXPECT_EQ(root_scroller.visible_area, gfx::Rect(kWindowSize));

  EXPECT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, OverflowClip) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style='margin: 0px;'>
        <style>
         #scroller {
           overflow:clip; width: 100vw; height:100vh;
           position:relative; top: 30px; left:50px;
         }
        </style>
        <div id='scroller'>
         <div style='width: 200vw; height: 300vh; background: grey;'></div>
        </div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_TRUE(root.content_attributes->node_interaction_info);
  ASSERT_TRUE(root.content_attributes->node_interaction_info->scroller_info);

  const auto& root_scroller =
      *root.content_attributes->node_interaction_info->scroller_info;
  EXPECT_EQ(root_scroller.scrolling_bounds.width(), kWindowSize.width() + 50);
  EXPECT_EQ(root_scroller.scrolling_bounds.height(), kWindowSize.height() + 30);
  EXPECT_EQ(root_scroller.visible_area, gfx::Rect(kWindowSize));

  EXPECT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, Anchors) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <a href='https://www.google.com'>Google</a>"
      "  <a href='https://www.youtube.com' rel='noopener "
      "noreferrer'>YouTube</a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  const auto& link = *root.children_nodes[0];
  CheckAnchorNode(link, blink::KURL("https://www.google.com/"), {});
  const auto& link_text = *link.children_nodes[0];
  CheckTextNode(link_text, "Google");

  CheckTextNode(*root.children_nodes[1], " ");

  const auto& link_with_rel = *root.children_nodes[2];
  CheckAnchorNode(link_with_rel, blink::KURL("https://www.youtube.com/"),
                  {mojom::blink::AIPageContentAnchorRel::kRelationNoOpener,
                   mojom::blink::AIPageContentAnchorRel::kRelationNoReferrer});
  const auto& link_with_rel_text = *link_with_rel.children_nodes[0];
  CheckTextNode(link_with_rel_text, "YouTube");
}

TEST_F(AIPageContentAgentTest, MathML_Fraction) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math display='block'>"
      "    <mfrac>"
      "      <mi>x</mi>"
      "      <mrow>"
      "        <mi>y</mi>"
      "        <mo>+</mo>"
      "        <mn>1</mn>"
      "      </mrow>"
      "    </mfrac>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(
      math_node,
      "<math><mfrac><mi>x</mi><mrow><mi>y</mi><mo>+</mo><mn>1</mn></mrow></"
      "mfrac></math>",
      /*expected_is_block=*/true);

  // Non-root elements (<mfrac>, <mrow>, <mi>) fall through to standard layout
  // extraction, attaching child kText nodes under kMath. Single characters in
  // <mi> default to text-transform: math-auto (Mathematical Italic).
  ASSERT_EQ(math_node.children_nodes.size(), 4u);
  // Mathematical italic small x (U+1D465)
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));
  // Mathematical italic small y (U+1D466)
  CheckTextNode(*math_node.children_nodes[1], String(u"\u{1D466}"));
  CheckTextNode(*math_node.children_nodes[2], "+");
  CheckTextNode(*math_node.children_nodes[3], "1");
}

TEST_F(AIPageContentAgentTest, MathML_TableAndMatrix) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mtable>"
      "      <mtr>"
      "        <mtd><mi>a</mi></mtd>"
      "        <mtd><mi>b</mi></mtd>"
      "      </mtr>"
      "      <mtr>"
      "        <mtd><mi>c</mi></mtd>"
      "        <mtd><mi>d</mi></mtd>"
      "      </mtr>"
      "    </mtable>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(
      math_node,
      "<math><mtable><mtr><mtd><mi>a</mi></mtd><mtd><mi>b</mi></mtd></mtr>"
      "<mtr><mtd><mi>c</mi></mtd><mtd><mi>d</mi></mtd></mtr></mtable></math>",
      /*expected_is_block=*/false);

  // <mtable>/<mtr>/<mtd> use LayoutTable/LayoutTableRow/LayoutTableCell and
  // extract as a standard table subtree beneath kMath.
  ASSERT_EQ(math_node.children_nodes.size(), 1u);
  const auto& table_node = *math_node.children_nodes[0];
  CheckTableNode(table_node);
  ASSERT_EQ(table_node.children_nodes.size(), 2u);

  const auto& first_row = *table_node.children_nodes[0];
  CheckTableRowNode(first_row, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(first_row.children_nodes.size(), 2u);
  CheckTableCellNode(*first_row.children_nodes[0]);
  ASSERT_EQ(first_row.children_nodes[0]->children_nodes.size(), 1u);
  // Mathematical italic small a (U+1D44E)
  CheckTextNode(*first_row.children_nodes[0]->children_nodes[0],
                String(u"\u{1D44E}"));
  CheckTableCellNode(*first_row.children_nodes[1]);
  ASSERT_EQ(first_row.children_nodes[1]->children_nodes.size(), 1u);
  // Mathematical italic small b (U+1D44F)
  CheckTextNode(*first_row.children_nodes[1]->children_nodes[0],
                String(u"\u{1D44F}"));

  const auto& second_row = *table_node.children_nodes[1];
  CheckTableRowNode(second_row, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(second_row.children_nodes.size(), 2u);
  CheckTableCellNode(*second_row.children_nodes[0]);
  ASSERT_EQ(second_row.children_nodes[0]->children_nodes.size(), 1u);
  // Mathematical italic small c (U+1D450)
  CheckTextNode(*second_row.children_nodes[0]->children_nodes[0],
                String(u"\u{1D450}"));
  CheckTableCellNode(*second_row.children_nodes[1]);
  ASSERT_EQ(second_row.children_nodes[1]->children_nodes.size(), 1u);
  // Mathematical italic small d (U+1D451)
  CheckTextNode(*second_row.children_nodes[1]->children_nodes[0],
                String(u"\u{1D451}"));
}

TEST_F(AIPageContentAgentTest, MathML_TokenVsEmptySpace) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mi>x</mi>"
      "    <mspace width='10px'/>"
      "    <mo>+</mo>"
      "    <mn>2</mn>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mi>x</mi><mspace></mspace><mo>+</mo><mn>2</mn></math>",
                /*expected_is_block=*/false);

  // mspace produces no LayoutText, so only the text from mi, mo, mn is
  // extracted.
  ASSERT_EQ(math_node.children_nodes.size(), 3u);
  // Mathematical italic small x (U+1D465) due to text-transform: math-auto.
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));
  CheckTextNode(*math_node.children_nodes[1], "+");
  CheckTextNode(*math_node.children_nodes[2], "2");
}

TEST_F(AIPageContentAgentTest, MathML_ComplexElements) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <msubsup>"
      "      <mi>x</mi>"
      "      <mn>1</mn>"
      "      <mn>2</mn>"
      "    </msubsup>"
      "    <msqrt>"
      "      <mi>y</mi>"
      "    </msqrt>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(
      math_node,
      "<math><msubsup><mi>x</mi><mn>1</mn><mn>2</mn></msubsup><msqrt><mi>y</"
      "mi></msqrt></math>",
      /*expected_is_block=*/false);

  // As in MathML_Fraction, the non-root MathML elements are skipped by
  // the generic branches for having no content of their own, so their text is
  // extracted as direct child kText nodes under the root kMath node.
  ASSERT_EQ(math_node.children_nodes.size(), 4u);
  // Mathematical italic small x (U+1D465)
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));
  CheckTextNode(*math_node.children_nodes[1], "1");
  CheckTextNode(*math_node.children_nodes[2], "2");
  // Mathematical italic small y (U+1D466)
  CheckTextNode(*math_node.children_nodes[3], String(u"\u{1D466}"));
}

// MathJax/KaTeX commonly place assistive MathML inside a 1x1 clipped container
// for screen readers; verify it is still extracted because it is technically
// displayed.
TEST_F(AIPageContentAgentTest, MathML_VisuallyClippedAssistiveContent) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <nobr aria-hidden='true'><span>2pi / 6</span></nobr>"
      "  <span style='position: absolute !important; clip: rect(1px, 1px, 1px, "
      "1px); width: 1px; height: 1px; overflow: hidden;'>"
      "    <math>"
      "      <mfrac>"
      "        <mrow><mn>2</mn><mi>π</mi></mrow>"
      "        <mn>6</mn>"
      "      </mfrac>"
      "    </math>"
      "  </span>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto* math_node = FindNodeBySelector("math");
  ASSERT_TRUE(math_node);
  CheckMathNode(
      *math_node,
      String(u"<math><mfrac><mrow><mn>2</mn><mi>\u03C0</mi></mrow><mn>6</mn></"
             u"mfrac></math>"),
      /*expected_is_block=*/false);
  ASSERT_EQ(math_node->children_nodes.size(), 3u);
  CheckTextNode(*math_node->children_nodes[0], "2");
  // Mathematical italic small pi (U+1D70B) due to text-transform: math-auto.
  CheckTextNode(*math_node->children_nodes[1], String(u"\u{1D70B}"));
  CheckTextNode(*math_node->children_nodes[2], "6");
}

// Invisible <math> roots (display:none and visibility:hidden) are omitted from
// extracted page content.
TEST_F(AIPageContentAgentTest, MathML_HiddenRootsOmitted) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math style='display: none;'><mi>x</mi></math>"
      "  <math style='visibility: hidden;'><mi>y</mi></math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  EXPECT_TRUE(ContentRootNode().children_nodes.empty());
}

// Hidden subtrees inside a visible <math> formula (display:none,
// visibility:hidden, and <mphantom>) are omitted from both stripped_mathml and
// descendant text nodes.
TEST_F(AIPageContentAgentTest, MathML_HiddenSubtreeInsideVisibleFormula) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mrow>"
      "      <mi>a</mi>"
      "      <mrow style='display: none'><mi>b</mi></mrow>"
      "      <mrow style='visibility: hidden'><mi>c</mi></mrow>"
      "      <mphantom><mi>d</mi></mphantom>"
      "      <mi>e</mi>"
      "    </mrow>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node, "<math><mrow><mi>a</mi><mi>e</mi></mrow></math>",
                /*expected_is_block=*/false);

  ASSERT_EQ(math_node.children_nodes.size(), 2u);
  // Mathematical italic small a (U+1D44E) and e (U+1D452).
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D44E}"));
  CheckTextNode(*math_node.children_nodes[1], String(u"\u{1D452}"));
}

// Non-first children of <semantics> (including <annotation>, <annotation-xml>,
// and additional MathML children hidden by UA stylesheet rules) are omitted
// from stripped_mathml and do not generate layout text.
TEST_F(AIPageContentAgentTest, MathML_SemanticsAndAnnotations) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <semantics>"
      "      <mrow><mi>x</mi></mrow>"
      "      <mrow><mi>y</mi></mrow>"
      "      <annotation encoding='application/x-tex'>x</annotation>"
      "      <annotation-xml encoding='MathML-Content'>"
      "        <ci>x</ci>"
      "      </annotation-xml>"
      "    </semantics>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><semantics><mrow><mi>x</mi></mrow></semantics></math>",
                /*expected_is_block=*/false);
  ASSERT_EQ(math_node.children_nodes.size(), 1u);
  // Mathematical italic small x (U+1D465)
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));
}

TEST_F(AIPageContentAgentTest, MathML_ActionableElements) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math style='display: block; width: 100px; height: 50px;'>"
      "    <mi style='display: inline-block; width: 40px; height: "
      "20px;'>sin</mi>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto options = mojom::blink::AIPageContentOptions::New();
  options->mode = mojom::blink::AIPageContentMode::kActionableElements;
  GetAIPageContent(std::move(options));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node, "<math><mi>sin</mi></math>",
                /*expected_is_block=*/true);
  ASSERT_TRUE(math_node.content_attributes->geometry);
  EXPECT_FALSE(
      math_node.content_attributes->geometry->outer_bounding_box.IsEmpty());

  // The <mi> is an explicitly sized inline-block, so in actionable mode the
  // generic path keeps it as a container - the same node it produces when the
  // MathML feature is disabled. The text sits below it.
  ASSERT_EQ(math_node.children_nodes.size(), 1u);
  const auto& mi_node = *math_node.children_nodes[0];
  CheckContainerNode(mi_node);
  ASSERT_EQ(mi_node.children_nodes.size(), 1u);
  const auto& text_node = *mi_node.children_nodes[0];
  CheckTextNode(text_node, "sin");
  ASSERT_TRUE(text_node.content_attributes->geometry);
  EXPECT_FALSE(
      text_node.content_attributes->geometry->outer_bounding_box.IsEmpty());
}

TEST_F(AIPageContentAgentTest, MathML_Anchor_FeatureEnabled) {
  ScopedMathMLAnchorElementForTest enable_anchor(true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mrow>"
      "      <a href='https://example.com/variable_x' rel='noopener "
      "noreferrer'>"
      "        <mi>x</mi>"
      "      </a>"
      "      <mo>+</mo>"
      "      <mn>1</mn>"
      "    </mrow>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mrow><a><mi>x</mi></a><mo>+</mo><mn>1</mn></mrow></"
                "math>",
                /*expected_is_block=*/false);
  ASSERT_EQ(math_node.children_nodes.size(), 3u);

  const auto& anchor_node = *math_node.children_nodes[0];
  CheckAnchorNode(anchor_node, blink::KURL("https://example.com/variable_x"),
                  {mojom::blink::AIPageContentAnchorRel::kRelationNoOpener,
                   mojom::blink::AIPageContentAnchorRel::kRelationNoReferrer});
  ASSERT_EQ(anchor_node.children_nodes.size(), 1u);

  // Mathematical italic small x (U+1D465) due to text-transform: math-auto.
  CheckTextNode(*anchor_node.children_nodes[0], String(u"\u{1D465}"));

  CheckTextNode(*math_node.children_nodes[1], "+");
  CheckTextNode(*math_node.children_nodes[2], "1");
}

TEST_F(AIPageContentAgentTest, MathML_Anchor_FeatureDisabled) {
  CSSDefaultStyleSheets::TestingScope reset_ua_style_sheets;
  ScopedMathMLAnchorElementForTest disable_anchor(false);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mrow>"
      "      <a href='https://example.com/variable_x' rel='noopener "
      "noreferrer'>"
      "        <mi>x</mi>"
      "      </a>"
      "      <mo>+</mo>"
      "      <mn>1</mn>"
      "    </mrow>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mrow><a><mi>x</mi></a><mo>+</mo><mn>1</mn></mrow></"
                "math>",
                /*expected_is_block=*/false);

  // When MathMLAnchorElement is disabled, <a> is a generic MathMLElement
  // rather than an anchor node, so it is omitted from the content tree.
  // Its text child is directly attached under kMath.
  ASSERT_EQ(math_node.children_nodes.size(), 3u);
  // Mathematical italic small x (U+1D465) due to text-transform: math-auto.
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));
  CheckTextNode(*math_node.children_nodes[1], "+");
  CheckTextNode(*math_node.children_nodes[2], "1");
}

TEST_F(AIPageContentAgentTest, MathML_AnchorInteractive) {
  ScopedMathMLAnchorElementForTest enable_anchor(true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mrow>"
      "      <a href='https://example.com'><mi>sin</mi></a>"
      "    </mrow>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto options = mojom::blink::AIPageContentOptions::New();
  options->mode = mojom::blink::AIPageContentMode::kActionableElements;
  GetAIPageContent(std::move(options));

  const auto* anchor_node = FindNodeBySelector("a");
  ASSERT_TRUE(anchor_node);
  CheckAnchorNode(*anchor_node, blink::KURL("https://example.com/"), {});
  ASSERT_TRUE(anchor_node->content_attributes->node_interaction_info);
  EXPECT_FALSE(anchor_node->content_attributes->node_interaction_info
                   ->clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTest, MathML_FeatureDisabled) {
  ScopedAIPageContentIncludeMathMLForTest disable_mathml(false);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math><mrow><mi>x</mi></mrow></math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // With AIPageContentIncludeMathML disabled, no kMath nodes are extracted.
  EXPECT_FALSE(FindNodeBySelector("math"));
  // However, layout text inside the math element is still extracted
  // (transformed to mathematical italic small x U+1D465 due to text-transform:
  // math-auto).
  EXPECT_TRUE(
      TreeContainsTextSubstring(ContentRootNode(), String(u"\u{1D465}")));
}

TEST_F(AIPageContentAgentTest, MathML_InsideHtmlTable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <table>"
      "    <caption>Matrix Operations</caption>"
      "    <tr>"
      "      <td>Identity Matrix</td>"
      "      <td>"
      "        <math>"
      "          <mtable>"
      "            <mtr>"
      "              <mtd><mn>1</mn></mtd>"
      "              <mtd><mn>0</mn></mtd>"
      "            </mtr>"
      "            <mtr>"
      "              <mtd><mn>0</mn></mtd>"
      "              <mtd><mn>1</mn></mtd>"
      "            </mtr>"
      "          </mtable>"
      "        </math>"
      "      </td>"
      "    </tr>"
      "  </table>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  // Outer HTML table
  const auto& table = *root.children_nodes[0];
  CheckTableNode(table, "Matrix Operations");
  ASSERT_EQ(table.children_nodes.size(), 2u);

  const auto& caption = *table.children_nodes[0];
  CheckLabelWithText(caption, "Matrix Operations");

  const auto& row = *table.children_nodes[1];
  CheckTableRowNode(row, mojom::blink::AIPageContentTableRowType::kBody);
  ASSERT_EQ(row.children_nodes.size(), 2u);

  // Cell 1: regular text
  const auto& cell1 = *row.children_nodes[0];
  CheckTableCellNode(cell1);
  ASSERT_EQ(cell1.children_nodes.size(), 1u);
  CheckTextNode(*cell1.children_nodes[0], "Identity Matrix");

  // Cell 2: contains MathML matrix
  const auto& cell2 = *row.children_nodes[1];
  CheckTableCellNode(cell2);
  ASSERT_EQ(cell2.children_nodes.size(), 1u);

  const auto& math_node = *cell2.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mtable><mtr><mtd><mn>1</mn></mtd><mtd><mn>0</mn></"
                "mtd></mtr><mtr><mtd><mn>0</mn></mtd><mtd><mn>1</mn></mtd></"
                "mtr></mtable></math>",
                /*expected_is_block=*/false);
  // As in MathML_TableAndMatrix, the <mtable> extracts as a standard table
  // subtree beneath kMath.
  ASSERT_EQ(math_node.children_nodes.size(), 1u);
  const auto& math_table = *math_node.children_nodes[0];
  CheckTableNode(math_table);
  EXPECT_EQ(math_table.children_nodes.size(), 2u);
}

TEST_F(AIPageContentAgentTest, MathML_InHeadingAndParagraph) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <h1>Euler's Identity: <math><msup><mi>e</mi><mrow><mi>i</mi><mi>π</"
      "mi></mrow></msup><mo>+</mo><mn>1</mn><mo>=</mo><mn>0</mn></math></h1>"
      "  <p>Consider <math><msqrt><mi>x</mi></msqrt></math> for real x.</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  // Heading containing text and math
  const auto& h1 = *root.children_nodes[0];
  CheckHeadingNode(h1);
  ASSERT_EQ(h1.children_nodes.size(), 2u);
  CheckTextNode(*h1.children_nodes[0], "Euler's Identity: ");
  const auto& math1 = *h1.children_nodes[1];
  CheckMathNode(math1,
                String(u"<math><msup><mi>e</mi><mrow><mi>i</mi><mi>\u03C0</"
                       u"mi></mrow></msup><mo>+</mo><mn>1</mn><mo>=</mo>"
                       u"<mn>0</mn></math>"),
                /*expected_is_block=*/false);

  // Paragraph containing text and math
  const auto& p = *root.children_nodes[1];
  CheckParagraphNode(p);
  ASSERT_EQ(p.children_nodes.size(), 3u);
  CheckTextNode(*p.children_nodes[0], "Consider ");
  const auto& math2 = *p.children_nodes[1];
  CheckMathNode(math2, "<math><msqrt><mi>x</mi></msqrt></math>",
                /*expected_is_block=*/false);
  CheckTextNode(*p.children_nodes[2], " for real x.");
}

TEST_F(AIPageContentAgentTest, MathML_AttributeStrippingAndPreservation) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math alttext='Quadratic formula' class='math-display' "
      "style='font-size: 20px;' id='eq1' data-test='math' aria-label='Math "
      "formula' display='block'>"
      "    <mtable>"
      "      <mtr>"
      "        <mtd rowspan='2' columnspan='3' class='cell-class'>"
      "          <mi mathvariant='bold' id='varX' "
      "style='color:red'>x</mi>"
      "          <mo stretchy='true' lspace='0.2em'>+</mo>"
      "        </mtd>"
      "      </mtr>"
      "    </mtable>"
      "  </math>"
      "  <script>"
      "    document.getElementById('eq1').setAttributeNS("
      "        'http://example.com/ns', 'ns:alttext', 'collision');"
      "    document.getElementById('eq1').setAttribute('ALTTEXT', 'upper');"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  // Verify alttext, mathvariant, rowspan, and columnspan are preserved while
  // display, class, style, id, data-*, aria-*, stretchy, lspace, namespaced
  // ns:alttext, and case-mismatched ALTTEXT are stripped.
  CheckMathNode(
      math_node,
      "<math alttext=\"Quadratic formula\"><mtable><mtr><mtd rowspan=\"2\" "
      "columnspan=\"3\"><mi mathvariant=\"bold\">x</mi><mo>+</mo></mtd></mtr>"
      "</mtable></math>",
      /*expected_is_block=*/true);
}

TEST_F(AIPageContentAgentTest, MathML_OmitWhenExceedingSizeLimit) {
  base::HistogramTester histogram_tester;

  const String ten_k_xs(Vector<UChar>(10000, 'x'));
  StringBuilder mathml_builder;
  // ~100 KiB equation: exceeds the 64 KiB limit.
  mathml_builder.Append("<body><math>");
  for (int i = 0; i < 10; ++i) {
    mathml_builder.Append("<mrow><mi>");
    mathml_builder.Append(ten_k_xs);
    mathml_builder.Append("</mi></mrow>");
  }
  mathml_builder.Append("</math></body>");

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), mathml_builder.Utf8(),
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node1 = *root.children_nodes[0];
  // Because the serialized size exceeds 64 KiB, stripped_mathml must be
  // omitted (null), while descendant text nodes are still extracted.
  CheckMathNode(math_node1,
                /*expected_stripped_mathml=*/String(),
                /*expected_is_block=*/false);
  ASSERT_EQ(math_node1.children_nodes.size(), 10u);
  CheckTextNode(*math_node1.children_nodes[0], ten_k_xs);

  // Verify MathSerializedSize is not recorded when serialization aborts.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.AIPageContent.MathSerializedSize", 0);
}

TEST_F(AIPageContentAgentTest, MathML_WhitespaceHandlingInMtextVsContainer) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>\n"
      "    <mrow>\n"
      "      <mi>x</mi>\n"
      "      <mo>=</mo>\n"
      "      <ms>  str  </ms>\n"
      "      <mtext>  if  </mtext>\n"
      "      <mi>y</mi>\n"
      "      <mo>&gt;</mo>\n"
      "      <mn>1</mn>\n"
      "    </mrow>\n"
      "  </math>\n"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& math_node = *root.children_nodes[0];
  // Verify indentation whitespace is stripped, <mtext> and <ms> spaces are
  // preserved in `stripped_mathml` (while collapsed in rendered child text
  // nodes), and > is escaped to &gt;.
  CheckMathNode(math_node,
                "<math><mrow><mi>x</mi><mo>=</mo><ms>  str  </ms><mtext>  if  "
                "</mtext><mi>y</mi><mo>&gt;</mo><mn>1</mn></mrow></math>",
                /*expected_is_block=*/false);

  ASSERT_EQ(math_node.children_nodes.size(), 7u);
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));  // x
  CheckTextNode(*math_node.children_nodes[1], "=");
  CheckTextNode(*math_node.children_nodes[2], "str");
  CheckTextNode(*math_node.children_nodes[3], "if");
  CheckTextNode(*math_node.children_nodes[4], String(u"\u{1D466}"));  // y
  CheckTextNode(*math_node.children_nodes[5], ">");
  CheckTextNode(*math_node.children_nodes[6], "1");
}

TEST_F(AIPageContentAgentTest, MathML_EntityAndAttributeEscaping) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math alttext='f(x) &lt; g(x) &amp; \"test\" $x$'>"
      "    <mrow>"
      "      <mi>a</mi>"
      "      <mo>&lt;</mo>"
      "      <mi>b</mi>"
      "      <mo>&amp;</mo>"
      "      <mi>c</mi>"
      "      <mtext>costs $5</mtext>"
      "    </mrow>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  // '$' is escaped in both text and attribute values: left bare, a model
  // reading this inside math delimiters would take it for the end of the
  // equation.
  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(
      math_node,
      "<math alttext=\"f(x) &lt; g(x) &amp; &quot;test&quot; &#36;x&#36;\">"
      "<mrow><mi>a</mi><mo>&lt;</mo><mi>b</mi><mo>&amp;</mo><mi>c</mi>"
      "<mtext>costs &#36;5</mtext></mrow></math>",
      /*expected_is_block=*/false);
  ASSERT_EQ(math_node.children_nodes.size(), 6u);
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D44E}"));  // a
  CheckTextNode(*math_node.children_nodes[1], "<");
  CheckTextNode(*math_node.children_nodes[2], String(u"\u{1D44F}"));  // b
  CheckTextNode(*math_node.children_nodes[3], "&");
  CheckTextNode(*math_node.children_nodes[4], String(u"\u{1D450}"));  // c
  CheckTextNode(*math_node.children_nodes[5], "costs $5");
}

TEST_F(AIPageContentAgentTest, MathML_WrappedByHtmlAnchor) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <a href='https://example.com/math'>"
      "    <math><mi>x</mi><mo>+</mo><mn>1</mn></math>"
      "  </a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& anchor_node = *root.children_nodes[0];
  CheckAnchorNode(anchor_node, blink::KURL("https://example.com/math"), {});
  ASSERT_EQ(anchor_node.children_nodes.size(), 1u);

  const auto& math_node = *anchor_node.children_nodes[0];
  CheckMathNode(math_node, "<math><mi>x</mi><mo>+</mo><mn>1</mn></math>",
                /*expected_is_block=*/false);
  ASSERT_EQ(math_node.children_nodes.size(), 3u);
}

TEST_F(AIPageContentAgentTest, MathML_EmptyMathElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body><math></math></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node, "<math></math>", /*expected_is_block=*/false);
  EXPECT_TRUE(math_node.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, MathML_ScriptAndStyleDropped) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <mi>x</mi>"
      "    <script>var bad = 1;</script>"
      "    <style>mi { color: red; }</style>"
      "    <mtext>ok<script>var bad2 = 2;</script><style>b{}</style></mtext>"
      "    <mo>+</mo>"
      "    <mn>1</mn>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mi>x</mi><mtext>ok</mtext><mo>+</mo><mn>1</mn></math>",
                /*expected_is_block=*/false);
}

TEST_F(AIPageContentAgentTest, MathML_ForeignElementsUnwrapped) {
  // Verifies that foreign HTML/SVG elements inside MathML token elements are
  // unwrapped to their visible text while stray/hidden text is omitted and
  // nested <math> is serialized inline.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      // Stray text outside token elements is omitted, whereas text in <mtd>
      // is layout-backed and kept.
      "    <mrow>stray</mrow>"
      "    <mtable><mtr><mtd>1</mtd></mtr></mtable>"
      // Foreign <svg><text> inside <mi> is unwrapped to its text.
      "    <mi><svg><text>x</text></svg></mi>"
      // Inside <mtext>, inline HTML tags are unwrapped while preserving
      // spaces, hidden spans and SVG formatting whitespace are omitted, and
      // nested <math> is serialized inline.
      "    <mtext>if <b>n</b><span> </span>"
      "<span style='display: none'>hidden</span>"
      "<span style='visibility: hidden'>invisible</span>"
      "<i>is</i> odd <svg>stray\n <text>w</text></svg> "
      "<math><mi>k</mi></math></mtext>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(math_node,
                "<math><mrow></mrow>"
                "<mtable><mtr><mtd>1</mtd></mtr></mtable><mi>x</mi>"
                "<mtext>if n is odd w <math><mi>k</mi></math></mtext></math>",
                /*expected_is_block=*/false);
  // Nested <math> inside <mtext> does not generate a duplicate kMath node.
  EXPECT_FALSE(math_node.children_nodes.empty());
  for (const auto& child : math_node.children_nodes) {
    EXPECT_NE(child->content_attributes->attribute_type,
              mojom::blink::AIPageContentAttributeType::kMath);
  }
}

TEST_F(AIPageContentAgentTest, MathML_UnknownMathMLTagsPreserved) {
  // Unrecognized or deprecated MathML tags (like <menclose> and <foo>) are
  // parsed into the MathML namespace as MathMLElements and preserve their tag
  // names and allowlisted attributes.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math>"
      "    <msup>"
      "      <menclose notation='box' alttext='boxed x'><mi>x</mi></menclose>"
      "      <foo><mn>2</mn></foo>"
      "    </msup>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& math_node = *root.children_nodes[0];
  CheckMathNode(
      math_node,
      "<math><msup><menclose alttext=\"boxed x\"><mi>x</mi></menclose>"
      "<foo><mn>2</mn></foo></msup></math>",
      /*expected_is_block=*/false);
}

TEST_F(AIPageContentAgentTest, MathML_RecursionDepthCapped) {
  base::HistogramTester histogram_tester;

  // Override <mrow>'s default math display to inline to avoid slow O(N^3)
  // MathML layout and deep block layout recursion on deeply nested rows.
  StringBuilder html;
  html.Append("<body><style>mrow { display: inline; }</style><math>");
  // <math> is depth 1, 62 <mrow>s are depths 2..63, <mi> is depth 64, and its
  // text node "x" is depth 65, one past the 64-level cap.
  for (int i = 0; i < 62; ++i) {
    html.Append("<mrow>");
  }
  html.Append("<mi>x</mi>");
  for (int i = 0; i < 62; ++i) {
    html.Append("</mrow>");
  }
  html.Append("</math></body>");

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), html.Utf8(),
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& math_node = *root.children_nodes[0];

  // Exceeding the 64-level depth cap omits stripped_mathml so consumers fall
  // back to descendant nodes rather than reading a truncated equation.
  CheckMathNode(math_node, /*expected_stripped_mathml=*/String(),
                /*expected_is_block=*/false);

  ASSERT_EQ(math_node.children_nodes.size(), 1u);
  // Mathematical italic small x (U+1D465)
  CheckTextNode(*math_node.children_nodes[0], String(u"\u{1D465}"));

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.AIPageContent.MathSerializedSize", 0);
}

TEST_F(AIPageContentAgentTest, MathML_RecursionDepthAtCapSucceeds) {
  base::HistogramTester histogram_tester;

  // Override <mrow>'s default math display to inline to avoid slow O(N^3)
  // MathML layout and deep block layout recursion on deeply nested rows.
  StringBuilder html;
  StringBuilder expected;
  html.Append("<body><style>mrow { display: inline; }</style><math>");
  expected.Append("<math>");
  // <math> is depth 1, 61 <mrow>s are depths 2..62, <mi> is depth 63, and its
  // text node "x" is depth 64 (right at the 64-level cap).
  for (int i = 0; i < 61; ++i) {
    html.Append("<mrow>");
    expected.Append("<mrow>");
  }
  html.Append("<mi>x</mi>");
  expected.Append("<mi>x</mi>");
  for (int i = 0; i < 61; ++i) {
    html.Append("</mrow>");
    expected.Append("</mrow>");
  }
  html.Append("</math></body>");
  expected.Append("</math>");

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), html.Utf8(),
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  CheckMathNode(*root.children_nodes[0], expected.ReleaseString(),
                /*expected_is_block=*/false);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.AIPageContent.MathSerializedSize", 1);
}

TEST_F(AIPageContentAgentTest, MathML_WebkitTextSecurityRedacts) {
  // Verifies that -webkit-text-security on a <math> subtree redacts masked
  // token elements from both stripped_mathml and child text nodes, and that
  // redaction persists if the masking style is later removed.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <math id='masked_math' style='-webkit-text-security: disc;'>"
      "    <mi>x</mi><mo>=</mo><mn>42</mn>"
      "  </math>"
      "  <math>"
      "    <mi>y</mi><mo>=</mo>"
      "    <mtext id='masked_mtext' style='-webkit-text-security: disc;'>"
      "secret</mtext>"
      "  </math>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  // 1. <math> with -webkit-text-security: all masked token children (<mi>,
  // <mo>, <mn>) are omitted from stripped_mathml and children_nodes.
  const auto& redacted_math = *root.children_nodes[0];
  CheckMathNode(redacted_math, "<math></math>", /*expected_is_block=*/false);
  EXPECT_TRUE(redacted_math.children_nodes.empty());

  CheckTextNode(*root.children_nodes[1], " ");

  // 2. <math> with redacted descendants: omits redacted token elements from
  // stripped_mathml and children_nodes while preserving unredacted siblings.
  const auto& partial_math = *root.children_nodes[2];
  CheckMathNode(partial_math, "<math><mi>y</mi><mo>=</mo></math>",
                /*expected_is_block=*/false);
  ASSERT_EQ(partial_math.children_nodes.size(), 2u);
  CheckTextNode(*partial_math.children_nodes[0], String(u"\u{1D466}"));  // y
  CheckTextNode(*partial_math.children_nodes[1], "=");

  // 3. Remove the masking style (simulating a "show password" toggle) and
  // verify redaction persists.
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document->getElementById(AtomicString("masked_math"))
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("-webkit-text-security: none;"));
  document->getElementById(AtomicString("masked_mtext"))
      ->setAttribute(html_names::kStyleAttr,
                     AtomicString("-webkit-text-security: none;"));
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 3u);
  CheckMathNode(*root2.children_nodes[0], "<math></math>",
                /*expected_is_block=*/false);
  EXPECT_TRUE(root2.children_nodes[0]->children_nodes.empty());
  CheckTextNode(*root2.children_nodes[1], " ");
  CheckMathNode(*root2.children_nodes[2], "<math><mi>y</mi><mo>=</mo></math>",
                /*expected_is_block=*/false);
  ASSERT_EQ(root2.children_nodes[2]->children_nodes.size(), 2u);
}

TEST_F(AIPageContentAgentTest, NativeModalDialog) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <dialog id='welcomeDialog' style='position: absolute; overflow: "
      "visible;'>This is a dialog.</dialog>"
      "  <script>"
      "    const dialog = document.getElementById('welcomeDialog');"
      "    dialog.showModal();"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // Two nodes: the dialog and its backdrop.
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& backdrop = *root.children_nodes[0];
  CheckContainerNode(backdrop);

  const auto& dialog = *root.children_nodes[1];
  CheckModalDialogNode(dialog);

  ASSERT_EQ(dialog.children_nodes.size(), 1u);
  const auto& dialog_text = *dialog.children_nodes[0];
  CheckTextNode(dialog_text, "This is a dialog.");
}

TEST_F(AIPageContentAgentTest, NativeModelessDialog) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <dialog id='welcomeDialog'>This is a modeless dialog.</dialog>"
      "  <script>"
      "    const dialog = document.getElementById('welcomeDialog');"
      "    dialog.show();"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& dialog = *root.children_nodes[0];
  CheckModelessDialogNode(dialog);

  ASSERT_EQ(dialog.children_nodes.size(), 1u);
  const auto& dialog_text = *dialog.children_nodes[0];
  CheckTextNode(dialog_text, "This is a modeless dialog.");
}

TEST_F(AIPageContentAgentTest, AriaModalDialog) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div role='dialog' aria-modal='true'>This is an ARIA modal dialog."
      "</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& dialog = *root.children_nodes[0];
  CheckModalDialogNode(dialog);

  ASSERT_EQ(dialog.children_nodes.size(), 1u);
  const auto& dialog_text = *dialog.children_nodes[0];
  CheckTextNode(dialog_text, "This is an ARIA modal dialog.");
}

TEST_F(AIPageContentAgentTest, AriaModelessDialog) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div role='dialog'>This is an ARIA modeless dialog.</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& dialog = *root.children_nodes[0];
  CheckModelessDialogNode(dialog);

  ASSERT_EQ(dialog.children_nodes.size(), 1u);
  const auto& dialog_text = *dialog.children_nodes[0];
  CheckTextNode(dialog_text, "This is an ARIA modeless dialog.");
}

TEST_F(AIPageContentAgentTest, AriaAlertDialogDefaultsToModal) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div role='alertdialog'>This is an ARIA alert dialog.</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& dialog = *root.children_nodes[0];
  CheckModalDialogNode(dialog);

  ASSERT_EQ(dialog.children_nodes.size(), 1u);
  const auto& dialog_text = *dialog.children_nodes[0];
  CheckTextNode(dialog_text, "This is an ARIA alert dialog.");
}

TEST_F(AIPageContentAgentTest, TableWithAnonymousCells) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html>"
      "  <style>"
      "    #target {"
      "      display: table;"
      "    }"
      ""
      "    #target::before {"
      "      content: 'BEFORE';"
      "      display: table;"
      "    }"
      "  </style>"
      "  <div id='target'></div>"
      "</html>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& outer_table = *root.children_nodes[0];
  const auto& outer_table_cell = GetSingleTableCell(outer_table);
  ASSERT_EQ(outer_table_cell.children_nodes.size(), 1u);

  const auto& inner_table = *outer_table_cell.children_nodes[0];
  const auto& inner_table_cell = GetSingleTableCell(inner_table);

  EXPECT_EQ(inner_table_cell.children_nodes.size(), 1u);
  CheckTextNode(*inner_table_cell.children_nodes[0], "BEFORE");
}

TEST_F(AIPageContentAgentTest, ContentVisibilityHidden) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    div {"
      "      content-visibility: hidden"
      "    }"
      "  </style>"
      "  <div>text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& hidden_container = *root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRole(hidden_container,
                     mojom::blink::AIPageContentAnnotatedRole::kContentHidden);
  EXPECT_TRUE(hidden_container.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, ContentVisibilityHiddenActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #hidden {"
      "      content-visibility: hidden"
      "    }"
      "  </style>"
      "  <div id=hidden>hidden text</div>visible text"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Actionable mode exercises geometry and hit-testing paths used in
  // production APC requests.
  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& hidden_container = *root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRole(hidden_container,
                     mojom::blink::AIPageContentAnnotatedRole::kContentHidden);
  // Content-visibility hidden subtrees are represented but not expanded.
  EXPECT_TRUE(hidden_container.children_nodes.empty());
  // The container itself is laid out; actionable mode should capture its
  // geometry without forcing layout on descendants.
  EXPECT_TRUE(hidden_container.content_attributes->geometry);

  const auto& visible_text_node = *root.children_nodes[1];
  CheckTextNode(visible_text_node, "visible text");
  ASSERT_TRUE(visible_text_node.content_attributes->geometry);
  EXPECT_FALSE(visible_text_node.content_attributes->geometry
                   ->visible_bounding_box.IsEmpty());
}

TEST_F(AIPageContentAgentTest, ContentVisibilityHiddenIframeActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><style>iframe { content-visibility: hidden }</style>"
      "<iframe srcdoc='<div>hidden iframe text</div>'></iframe>"
      "  visible text</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Actionable mode exercises iframe geometry and traversal paths.
  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& iframe_node = *root.children_nodes[0];
  CheckIframeNode(iframe_node);
  CheckAnnotatedRole(iframe_node,
                     mojom::blink::AIPageContentAnnotatedRole::kContentHidden);
  // The iframe container is laid out, but its subtree should not be traversed
  // when display locks block layout/prepaint on children.
  EXPECT_TRUE(iframe_node.children_nodes.empty());
  ASSERT_TRUE(iframe_node.content_attributes->geometry);
  ASSERT_TRUE(iframe_node.content_attributes->iframe_data->content);
  EXPECT_TRUE(iframe_node.content_attributes->iframe_data->content
                  ->is_local_frame_data());
  // Display-locked iframes still provide frame data for browser conversion.
  EXPECT_GT(iframe_node.content_attributes->iframe_data->content
                ->get_local_frame_data()
                ->default_line_height_px,
            0u);

  const auto& visible_text_node = *root.children_nodes[1];
  CheckTextNode(visible_text_node, " visible text");
  ASSERT_TRUE(visible_text_node.content_attributes->geometry);
  EXPECT_FALSE(visible_text_node.content_attributes->geometry
                   ->visible_bounding_box.IsEmpty());
}

TEST_F(AIPageContentAgentTest, ContentVisibilityAuto) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #foo {"
      "      position: relative;"
      "      top: 8000px;"
      "      content-visibility: auto"
      "    }"
      "  </style>"
      "  <p id=foo>far text</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& foo_node = *root.children_nodes[0];
  CheckParagraphNode(foo_node);
  EXPECT_TRUE(foo_node.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, ContentVisibilityAutoInsideIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe srcdoc='"
      "    <style>"
      "      #foo {"
      "        position: relative;"
      "        top: 8000px;"
      "        content-visibility: auto;"
      "      }"
      "    </style>"
      "    <p id=foo>far text</p>"
      "  '></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe_node = *root.children_nodes[0];
  EXPECT_EQ(iframe_node.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  ASSERT_EQ(iframe_node.children_nodes.size(), 1u);
  const auto& iframe_root = *iframe_node.children_nodes[0];

  ASSERT_EQ(iframe_root.children_nodes.size(), 1u);
  const auto& foo_node = *iframe_root.children_nodes[0];
  CheckParagraphNode(foo_node);
  EXPECT_TRUE(foo_node.children_nodes.empty());
}

TEST_F(AIPageContentAgentTest, ContentVisibilityAutoFlagDisabled) {
  ScopedAIPageContentSkipContentVisibilityAutoForTest scoped_feature(false);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #foo {"
      "      position: relative;"
      "      top: 8000px;"
      "      content-visibility: auto"
      "    }"
      "  </style>"
      "  <p id=foo>far text</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& foo_node = *root.children_nodes[0];
  CheckParagraphNode(foo_node);
  ASSERT_EQ(foo_node.children_nodes.size(), 1u);

  const auto& text_node = *foo_node.children_nodes[0];
  CheckTextNode(text_node, "far text");
}

TEST_F(AIPageContentAgentTest, ContentVisibilityAutoWithHiddenUntilFound) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #foo {"
      "      position: relative;"
      "      top: 8000px;"
      "      content-visibility: auto;"
      "    }"
      "  </style>"
      "  <div hidden=until-found>outside hidden text</div>"
      "  <div id=foo>"
      "    <div hidden=until-found>inside auto hidden text</div>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(TreeContainsTextSubstring(root, "outside hidden text"));
  EXPECT_FALSE(TreeContainsTextSubstring(root, "inside auto hidden text"));
}

TEST_F(AIPageContentAgentTest, ClosedDetails) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <details>"
      "    <summary>summary text</summary>"
      "    details hidden text"
      "  </details>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(TreeContainsTextSubstring(root, "summary text"));
  EXPECT_TRUE(TreeContainsTextSubstring(root, "details hidden text"));
}

TEST_F(AIPageContentAgentTest, HiddenUntilFound) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      margin: 0; font-size: 100px;"
      "    }"
      "  </style>"
      "  <header hidden=until-found>hidden text</header><div>visible text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 2u);

  const auto& hidden_container = *root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRoles(
      hidden_container,
      {mojom::blink::AIPageContentAnnotatedRole::kHeader,
       mojom::blink::AIPageContentAnnotatedRole::kContentHidden});
  EXPECT_EQ(hidden_container.children_nodes.size(), 1u);

  const auto& hidden_text_node = *hidden_container.children_nodes[0];
  CheckTextNode(hidden_text_node, "hidden text");

  const auto& visible_text_node = *root.children_nodes[1];
  CheckTextNode(visible_text_node, "visible text");
}

TEST_F(AIPageContentAgentTest, HiddenUntilFoundNoInvalidationAllowed) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <style>
          body {
            margin: 0; font-size: 100px;
          }
        </style>
        <header hidden=until-found>hidden text</header><div>visible text</div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  LocalFrameView::InvalidationDisallowedScope disallow(
      *helper_.LocalMainFrame()->GetFrame()->View());
  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 2u);

  const auto& hidden_container = *root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRoles(
      hidden_container,
      {mojom::blink::AIPageContentAnnotatedRole::kHeader,
       mojom::blink::AIPageContentAnnotatedRole::kContentHidden});
  EXPECT_TRUE(hidden_container.children_nodes.empty());

  const auto& visible_text_node = *root.children_nodes[1];
  CheckTextNode(visible_text_node, "visible text");
}

TEST_F(AIPageContentAgentTest, HiddenUntilFoundGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      margin: 0; font-size: 100px;"
      "    }"
      "  </style>"
      "  <header hidden=until-found>hidden text</header>visible text"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 2u);

  const auto& hidden_container = *root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRoles(
      hidden_container,
      {mojom::blink::AIPageContentAnnotatedRole::kHeader,
       mojom::blink::AIPageContentAnnotatedRole::kContentHidden});
  EXPECT_EQ(hidden_container.children_nodes.size(), 1u);

  ASSERT_TRUE(hidden_container.content_attributes->geometry);
  const auto& hidden_container_geometry =
      *hidden_container.content_attributes->geometry;

  const auto& hidden_text_node = *hidden_container.children_nodes[0];
  CheckTextNode(hidden_text_node, "hidden text");
  ASSERT_TRUE(hidden_text_node.content_attributes->geometry);
  const auto& hidden_text_geometry =
      *hidden_text_node.content_attributes->geometry;
  CheckAlmostEquals(hidden_text_geometry.outer_bounding_box.origin(),
                    gfx::Point(0, 0));
  EXPECT_FALSE(hidden_text_geometry.outer_bounding_box.IsEmpty());
  EXPECT_TRUE(hidden_text_geometry.visible_bounding_box.IsEmpty());

  // The container's own layout size is empty. APC repairs its outer box from
  // the hidden descendant, but does not give it visible geometry or fragments.
  EXPECT_EQ(hidden_container_geometry.outer_bounding_box,
            hidden_text_geometry.outer_bounding_box);
  EXPECT_TRUE(hidden_container_geometry.visible_bounding_box.IsEmpty());
  EXPECT_TRUE(
      hidden_container_geometry.fragment_visible_bounding_boxes.empty());

  const auto& visible_text_node = *root.children_nodes[1];
  CheckTextNode(visible_text_node, "visible text");
  EXPECT_TRUE(visible_text_node.content_attributes->geometry);
  const auto& visible_text_geometry =
      *visible_text_node.content_attributes->geometry;
  CheckAlmostEquals(visible_text_geometry.outer_bounding_box.origin(),
                    gfx::Point(0, 0));
  EXPECT_FALSE(visible_text_geometry.outer_bounding_box.IsEmpty());
  EXPECT_EQ(visible_text_geometry.outer_bounding_box,
            visible_text_geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest, HiddenUntilFoundInsideIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      margin: 0;"
      "      font-size: 100px;"
      "    }"
      "  </style>"
      "  <iframe srcdoc='<div hidden=until-found>hidden "
      "text</div>'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe_node = *root.children_nodes[0];
  EXPECT_EQ(iframe_node.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_EQ(iframe_node.children_nodes.size(), 1u);
  const auto& iframe_root = *iframe_node.children_nodes[0];

  EXPECT_EQ(iframe_root.children_nodes.size(), 1u);
  const auto& hidden_container = *iframe_root.children_nodes[0];
  CheckContainerNode(hidden_container);
  CheckAnnotatedRole(hidden_container,
                     mojom::blink::AIPageContentAnnotatedRole::kContentHidden);
  EXPECT_EQ(hidden_container.children_nodes.size(), 1u);

  const auto& hidden_text_node = *hidden_container.children_nodes[0];
  CheckTextNode(hidden_text_node, "hidden text");
}

TEST_F(AIPageContentAgentTest, HiddenUntilFoundOnIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    body {"
      "      margin: 0;"
      "      font-size: 100px;"
      "    }"
      "  </style>"
      "  <iframe hidden=until-found srcdoc='<div>hidden "
      "text</div>'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe_node = *root.children_nodes[0];
  EXPECT_EQ(iframe_node.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_EQ(iframe_node.children_nodes.size(), 1u);
  const auto& iframe_root = *iframe_node.children_nodes[0];

  const auto& hidden_text_node = *iframe_root.children_nodes[0];
  CheckTextNode(hidden_text_node, "hidden text");
}

TEST_F(AIPageContentAgentTest, HiddenUntilFoundAcrossMultipleFrames) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div hidden=until-found>main hidden text</div>"
      "  <iframe srcdoc='<div hidden=until-found>iframe 1 hidden "
      "text</div>'></iframe>"
      "  <iframe srcdoc='<div hidden=until-found>iframe 2 hidden "
      "text</div>'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(TreeContainsTextSubstring(root, "main hidden text"));
  EXPECT_TRUE(TreeContainsTextSubstring(root, "iframe 1 hidden text"));
  EXPECT_TRUE(TreeContainsTextSubstring(root, "iframe 2 hidden text"));

  Document* main_doc = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(main_doc);
  EXPECT_FALSE(
      main_doc->GetDisplayLockDocumentState().ActivatableDisplayLocksForced(
          /*is_auto=*/true));
  EXPECT_FALSE(
      main_doc->GetDisplayLockDocumentState().ActivatableDisplayLocksForced(
          /*is_auto=*/false));
  main_doc->View()->ForAllChildLocalFrameViews([](LocalFrameView& frame_view) {
    if (Document* child_doc = frame_view.GetFrame().GetDocument()) {
      EXPECT_FALSE(child_doc->GetDisplayLockDocumentState()
                       .ActivatableDisplayLocksForced(
                           /*is_auto=*/true));
      EXPECT_FALSE(child_doc->GetDisplayLockDocumentState()
                       .ActivatableDisplayLocksForced(
                           /*is_auto=*/false));
    }
  });
}

#if DCHECK_IS_ON()
TEST_F(AIPageContentAgentTest, AutoBuildRunsDuringDOMContentLoadedDispatch) {
  base::test::MockLog log;
  // Allow unrelated INFO logs; we only assert on the auto-build dump below.
  EXPECT_CALL(log, Log(logging::LOGGING_INFO, testing::_, testing::_,
                       testing::_, testing::Not(testing::HasSubstr("<Root>"))))
      .Times(testing::AnyNumber());
  // Start capturing early so we can assert that no auto-build dump appears
  // until we invoke RunAutoBuildAfterDOMContentLoadedForTesting().
  log.StartCapturingLogs();

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body><div>Auto build content</div></body>",
      url_test_helpers::ToKURL("http://example.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);

  // Establish a stable lifecycle baseline so the auto-build checks are not
  // influenced by unrelated pending layout or style updates.
  view->UpdateAllLifecyclePhasesForTest();

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(*document);
  ASSERT_TRUE(agent);
  EXPECT_EQ(AIPageContentAgent::From(*document), agent);

  // Simulate DOMContentLoaded dispatch still being in progress by forcing the
  // parsing state to "in DCL".
  document->SetParsingState(Document::kInDOMContentLoaded);

  // Auto-build should not run until we explicitly invoke it below. This
  // enforces that the unit-test guard in ListenForDOMContentLoadedForAutoBuild
  // keeps auto-build from being scheduled implicitly in blink_unittests.
  EXPECT_CALL(log, Log(logging::LOGGING_INFO, testing::_, testing::_,
                       testing::_, testing::HasSubstr("<Root>")))
      .Times(0);
  test::RunPendingTasks();
  log.StopCapturingLogs();
  testing::Mock::VerifyAndClearExpectations(&log);
  EXPECT_CALL(log, Log(logging::LOGGING_INFO, testing::_, testing::_,
                       testing::_, testing::Not(testing::HasSubstr("<Root>"))))
      .Times(testing::AnyNumber());

  // Invoke the auto-build entry point directly to keep the test deterministic;
  // it should run while DOMContentLoaded dispatch is in progress.
  EXPECT_CALL(log, Log(logging::LOGGING_INFO, testing::_, testing::_,
                       testing::_, testing::HasSubstr("<Root>")))
      .Times(1);
  log.StartCapturingLogs();
  agent->RunAutoBuildAfterDOMContentLoadedForTesting();
  test::RunPendingTasks();
  log.StopCapturingLogs();
  testing::Mock::VerifyAndClearExpectations(&log);

  // Auto-build runs while parsing is still in the DOMContentLoaded phase.

  // Once parsing is finished and lifecycle updates complete, auto-build should
  // still run without triggering lifecycle DCHECKs.
  document->SetParsingState(Document::kFinishedParsing);
  view->UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  WebViewImpl* web_view = document->GetPage()->GetChromeClient().GetWebView();
  ASSERT_TRUE(web_view);
  EXPECT_FALSE(web_view->GetPagePopup());

  // Re-run the auto-build entry point now that parsing is finished. This should
  // synchronously execute the auto-build path without crashing.
  EXPECT_CALL(log, Log(logging::LOGGING_INFO, testing::_, testing::_,
                       testing::_, testing::HasSubstr("<Root>")))
      .Times(1);
  log.StartCapturingLogs();
  agent->RunAutoBuildAfterDOMContentLoadedForTesting();
  test::RunPendingTasks();
  log.StopCapturingLogs();
}
#endif  // #if DCHECK_IS_ON()

TEST_F(AIPageContentAgentTest, LineBreak) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<div style=\"width: 100px; height:100px\">"
      "Lorem Ipsum is simply dummy text of the printing and "
      "typesetting industry.<br>Lorem Ipsum has been the "
      "industry's standard dummy text ever since the 1500s, "
      "when an unknown printer took a galley of type and "
      "scrambled it to make a type specimen book. It has "
      "survived not only five centuries, but also the leap "
      "into electronic typesetting, remaining essentially "
      "unchanged. It was popularised in the 1960s with the "
      "release of Letraset sheets containing Lorem Ipsum "
      "passages, and more recently with desktop publishing "
      "software like Aldus PageMaker including versions of "
      "Lorem Ipsum."
      "</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 3u);
  CheckTextNode(*root.children_nodes[0],
                "Lorem Ipsum is simply dummy text of the printing and "
                "typesetting industry.");
  CheckTextNode(*root.children_nodes[1], "\n");
  CheckTextNode(
      *root.children_nodes[2],
      "Lorem Ipsum has been the industry's standard dummy text ever since the "
      "1500s, when an unknown printer took a galley of type and scrambled it "
      "to make a type specimen book. It has survived not only five centuries, "
      "but also the leap into electronic typesetting, remaining essentially "
      "unchanged. It was popularised in the 1960s with the release of Letraset "
      "sheets containing Lorem Ipsum passages, and more recently with desktop "
      "publishing software like Aldus PageMaker including versions of Lorem "
      "Ipsum.");
}

TEST_F(AIPageContentAgentTest, VisibilityHiddenOnSubtree) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    header {"
      "      visibility: hidden"
      "    }"
      "  </style>"
      "  <header>text</header>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, VisibilityHiddenOnParentOnly) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #parent {"
      "      visibility: hidden"
      "    }"
      "    #child {"
      "      visibility: visible"
      "    }"
      "  </style>"
      "  <header id=parent><div id=child>text</div></header>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& container = *root.children_nodes[0];
  CheckContainerNode(container);
  EXPECT_EQ(container.children_nodes.size(), 1u);

  const auto& text_node = *container.children_nodes[0];
  CheckTextNode(text_node, "text");
}

TEST_F(AIPageContentAgentTest, VisibilityHiddenOnIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    iframe {"
      "      visibility: hidden;"
      "    }"
      "  </style>"
      "  <iframe srcdoc='<div style='visibility: visible'>hidden "
      "text</div>'></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest,
       SkipUnclickableFixedOverlaysRespectsFeatureFlag) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <div id="unclickable"
               style="position: fixed; inset: 0; pointer-events: none;">
            Readable text
          </div>
          <div id="clickable" style="position: fixed;"></div>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  {
    ScopedAIPageContentSkipUnclickableFixedOverlaysForTest disable_feature(
        false);
    GetAIPageContentWithActionableElements();

    // Preserve the legacy output while the feature is off.
    EXPECT_TRUE(FindNodeBySelector("#unclickable"));
  }

  {
    ScopedAIPageContentSkipUnclickableFixedOverlaysForTest enable_feature(true);
    GetAIPageContentWithActionableElements();

    // Flatten the pointer-transparent wrapper without dropping its text.
    ExpectSelectorNotInApcOutput("#unclickable");
    EXPECT_TRUE(TreeContainsTextSubstring(ContentRootNode(), "Readable text"));
    EXPECT_TRUE(FindNodeBySelector("#clickable"));
  }
}

TEST_F(AIPageContentAgentTest, NoGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div>text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_FALSE(root.content_attributes->geometry);

  EXPECT_EQ(root.children_nodes.size(), 1u);
  const auto& text_node = *root.children_nodes[0];
  CheckTextNode(text_node, "text");
  EXPECT_FALSE(text_node.content_attributes->geometry);
}

TEST_F(AIPageContentAgentTest, FormWithTextInput) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form name='myform' action='https://example.com/submit'>"
      "    <label for='input1'>Lorem Ipsum</label>"
      "    <input type='text' id='input1' name='LI' value='Lorem'>"
      "    <label for='input2'>Ipsum Dolor</label>"
      "    <input type='text' id='input2' name='ID' value='Ipsum' required>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(
      *helper_.LocalMainFrame()->GetFrame()->GetDocument());
  ASSERT_TRUE(agent);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.content_attributes->form_data->form_name, "myform");
  // The form metadata must expose the normalized action URL so callers can
  // surface the submit destination.
  EXPECT_EQ(form.content_attributes->form_data->action_url,
            url_test_helpers::ToKURL("https://example.com/submit"));
  EXPECT_EQ(form.children_nodes.size(), 7u);

  CheckLabelWithText(*form.children_nodes[0], "Lorem Ipsum");
  CheckTextNode(*form.children_nodes[1], " ");

  const auto& text_input1 = *form.children_nodes[2];
  CheckFormControlNode(text_input1, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(text_input1.content_attributes->form_control_data->field_name,
            "LI");
  EXPECT_EQ(text_input1.content_attributes->form_control_data->field_value,
            "Lorem");
  EXPECT_EQ(text_input1.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_FALSE(text_input1.content_attributes->form_control_data->is_required);
  EXPECT_EQ(text_input1.children_nodes.size(), 1u);
  CheckContainerNode(*text_input1.children_nodes[0]);
  EXPECT_EQ(text_input1.children_nodes[0]->children_nodes.size(), 1u);
  CheckTextNode(*text_input1.children_nodes[0]->children_nodes[0], "Lorem");

  CheckTextNode(*form.children_nodes[3], " ");
  CheckLabelWithText(*form.children_nodes[4], "Ipsum Dolor");
  CheckTextNode(*form.children_nodes[5], " ");

  const auto& text_input2 = *form.children_nodes[6];
  CheckFormControlNode(text_input2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(text_input2.content_attributes->form_control_data->field_name,
            "ID");
  EXPECT_EQ(text_input2.content_attributes->form_control_data->field_value,
            "Ipsum");
  EXPECT_EQ(text_input2.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_TRUE(text_input2.content_attributes->form_control_data->is_required);
  EXPECT_EQ(text_input2.children_nodes.size(), 1u);
  CheckContainerNode(*text_input2.children_nodes[0]);
  EXPECT_EQ(text_input2.children_nodes[0]->children_nodes.size(), 1u);
  CheckTextNode(*text_input2.children_nodes[0]->children_nodes[0], "Ipsum");
}

TEST_F(AIPageContentAgentTest, AriaRequiredAndPlaceholderOnTextInput) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <input id='input' type='text' aria-required='true' "
      "aria-placeholder='Type here'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // ARIA required/placeholder should be surfaced for native text inputs when
  // the native attributes are not present, so we pick up author-provided ARIA
  // metadata without overriding native semantics.
  GetAIPageContent();

  const auto* input = FindNodeBySelector("#input");
  ASSERT_TRUE(input);
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  EXPECT_TRUE(input->content_attributes->form_control_data->is_required);
  EXPECT_EQ(input->content_attributes->form_control_data->placeholder,
            "Type here");
}

TEST_F(AIPageContentAgentTest, SuggestedValueDoesNotLeakIntoPlaceholder) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='pw' type='password' placeholder='Enter password'>"
      "    <input id='pw_no_ph' type='password'>"
      "    <input id='cc' type='text' aria-placeholder='Card number'>"
      "    <textarea id='note' placeholder='Notes'></textarea>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  To<TextControlElement>(document->getElementById(AtomicString("pw")))
      ->SetSuggestedValue("hunter2");
  To<TextControlElement>(document->getElementById(AtomicString("pw_no_ph")))
      ->SetSuggestedValue("secret");
  To<TextControlElement>(document->getElementById(AtomicString("cc")))
      ->SetSuggestedValue("4111111111111111");
  To<TextControlElement>(document->getElementById(AtomicString("note")))
      ->SetSuggestedValue("preview text");

  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  {
    auto options = GetAIPageContentOptionsForTest();
    options->include_passwords_for_redaction = true;
    GetAIPageContent(std::move(options));
  }

  const auto* pw = FindNodeBySelector("#pw");
  ASSERT_TRUE(pw);
  CheckFormControlNode(*pw, mojom::blink::FormControlType::kInputPassword);
  EXPECT_EQ(pw->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_EQ(pw->content_attributes->form_control_data->placeholder,
            "Enter password");
  EXPECT_TRUE(pw->content_attributes->form_control_data->field_value.IsNull());
  EXPECT_TRUE(pw->children_nodes.empty());

  const auto* pw_no_ph = FindNodeBySelector("#pw_no_ph");
  ASSERT_TRUE(pw_no_ph);
  CheckFormControlNode(*pw_no_ph,
                       mojom::blink::FormControlType::kInputPassword);
  EXPECT_EQ(pw_no_ph->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_TRUE(
      pw_no_ph->content_attributes->form_control_data->placeholder.empty());
  EXPECT_TRUE(
      pw_no_ph->content_attributes->form_control_data->field_value.IsNull());
  EXPECT_TRUE(pw_no_ph->children_nodes.empty());

  EXPECT_EQ(Content()->visible_bounding_boxes_for_password_redaction.size(),
            2u);
  for (const gfx::Rect& rect :
       Content()->visible_bounding_boxes_for_password_redaction) {
    EXPECT_FALSE(rect.IsEmpty());
  }

  const auto* cc = FindNodeBySelector("#cc");
  ASSERT_TRUE(cc);
  CheckFormControlNode(*cc, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(cc->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_EQ(cc->content_attributes->form_control_data->placeholder,
            "Card number");
  EXPECT_TRUE(cc->content_attributes->form_control_data->field_value.empty());

  const auto* note = FindNodeBySelector("#note");
  ASSERT_TRUE(note);
  CheckFormControlNode(*note, mojom::blink::FormControlType::kTextArea);
  EXPECT_EQ(note->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_EQ(note->content_attributes->form_control_data->placeholder, "Notes");
  EXPECT_TRUE(note->content_attributes->form_control_data->field_value.empty());

  // Toggling `type="text"` without a user gesture does not clear
  // `SuggestedValue()`. The password input must remain redacted rather than
  // exposing plaintext via the shadow placeholder.
  auto* pw_input =
      To<HTMLInputElement>(document->getElementById(AtomicString("pw")));
  pw_input->setType(AtomicString("text"));
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  GetAIPageContent();

  const auto* toggled_pw = FindNodeBySelector("#pw");
  ASSERT_TRUE(toggled_pw);
  CheckFormControlNode(*toggled_pw, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(toggled_pw->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_EQ(toggled_pw->content_attributes->form_control_data->placeholder,
            "Enter password");
  EXPECT_TRUE(
      toggled_pw->content_attributes->form_control_data->field_value.IsNull());
  EXPECT_TRUE(toggled_pw->children_nodes.empty());

  // Clearing `SuggestedValue()` returns the control to
  // `kUnredacted_EmptyPassword`.
  pw_input->SetSuggestedValue(String());
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  GetAIPageContent();

  const auto* cleared_pw = FindNodeBySelector("#pw");
  ASSERT_TRUE(cleared_pw);
  EXPECT_EQ(cleared_pw->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kUnredacted_EmptyPassword);
  EXPECT_EQ(cleared_pw->content_attributes->form_control_data->placeholder,
            "Enter password");
}

TEST_F(AIPageContentAgentTest, AriaCheckedOnRoleCheckbox) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='checkbox' role='checkbox' aria-checked='true'>"
      "    ARIA Checkbox"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // ARIA-based controls should produce form control data when aria-checked is
  // provided, enabling actionable extraction for custom widgets.
  GetAIPageContent();

  const auto* checkbox = FindNodeBySelector("#checkbox");
  ASSERT_TRUE(checkbox);
  CheckFormControlNode(*checkbox,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_TRUE(checkbox->content_attributes->form_control_data->is_checked);
}

TEST_F(AIPageContentAgentTest, AriaRoleCheckboxWithoutProperties) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='checkbox' role='checkbox'>"
      "    ARIA Checkbox"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // An explicit ARIA role should be enough to surface form control metadata,
  // even when no other ARIA state or property is provided.
  GetAIPageContent();

  const auto* checkbox = FindNodeBySelector("#checkbox");
  ASSERT_TRUE(checkbox);
  CheckFormControlNode(*checkbox,
                       mojom::blink::FormControlType::kInputCheckbox);
}

TEST_F(AIPageContentAgentTest, AriaCheckedMixedOnRoleCheckbox) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='checkbox' role='checkbox' aria-checked='mixed'>"
      "    ARIA Checkbox"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Keep aria-checked handling simple by treating "mixed" as a truthy state
  // when the attribute is present, matching IsAriaAttributeTrue semantics.
  GetAIPageContent();

  const auto* checkbox = FindNodeBySelector("#checkbox");
  ASSERT_TRUE(checkbox);
  CheckFormControlNode(*checkbox,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_TRUE(checkbox->content_attributes->form_control_data->is_checked);
}

TEST_F(AIPageContentAgentTest, AriaReadOnlyOnRoleTextbox) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='textbox' role='textbox' aria-readonly='true'>"
      "    ARIA Textbox"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Readonly state should be exposed for ARIA-based textboxes so consumers can
  // avoid actions which would try to edit locked content.
  GetAIPageContent();

  const auto* textbox = FindNodeBySelector("#textbox");
  ASSERT_TRUE(textbox);
  CheckFormControlNode(*textbox, mojom::blink::FormControlType::kInputText);
  EXPECT_TRUE(textbox->content_attributes->form_control_data->is_readonly);
}

TEST_F(AIPageContentAgentTest, NativeReadOnlyTextInput) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <input id='input' type='text' readonly>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Native readonly must be surfaced so consumers can avoid editing.
  GetAIPageContent();

  const auto* input = FindNodeBySelector("#input");
  ASSERT_TRUE(input);
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  EXPECT_TRUE(input->content_attributes->form_control_data->is_readonly);
}

TEST_F(AIPageContentAgentTest, ExplicitAutocompleteSignals) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <datalist id="fruits">
          <option value="Apple"></option>
        </datalist>
        <div id="not-a-datalist"></div>
        <input id="datalist-input" type="text" list="fruits">
        <input id="missing-datalist" type="text" list="does-not-exist">
        <input id="non-datalist-list" type="text" list="not-a-datalist">
        <input id="password-datalist" type="password" list="fruits">
        <input id="range-datalist" type="range" list="fruits"
               aria-autocomplete="list">
        <input id="number-autocomplete" type="number" aria-autocomplete="list">
        <input id="aria-inline" type="text" aria-autocomplete="inline">
        <input id="aria-list" type="text" aria-autocomplete=" LIST ">
        <input id="aria-both" type="text" role="combobox" aria-autocomplete="Both">
        <input id="aria-none" type="text" aria-autocomplete="none">
        <input id="aria-invalid" type="text" aria-autocomplete="invalid">
        <input id="aria-whitespace" type="text" aria-autocomplete="   ">
        <input id="button-autocomplete" type="button" value="Click"
               aria-autocomplete="list">
        <textarea id="textarea-both" aria-autocomplete="both"></textarea>
        <div id="aria-textbox" role="textbox" aria-autocomplete="list">Text</div>
        <div id="aria-searchbox" role="searchbox"
             aria-autocomplete="inline">Search</div>
        <div id="aria-combobox" role="combobox"
             aria-autocomplete="list">Combo</div>
        <div id="aria-checkbox" role="checkbox"
             aria-autocomplete="list">Check</div>
        <input id="key-listener" type="text" onkeydown="return true;">
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  using AriaAutocomplete = mojom::blink::AIPageContentAriaAutocomplete;

  auto expect_form_control =
      [&](const char* selector, mojom::blink::FormControlType expected_type,
          bool expected_has_datalist,
          std::optional<AriaAutocomplete> expected_aria_autocomplete) {
        SCOPED_TRACE(selector);
        const auto* node = FindNodeBySelector(selector);
        ASSERT_TRUE(node);
        ASSERT_TRUE(node->content_attributes->form_control_data);
        CheckFormControlNode(*node, expected_type);
        EXPECT_EQ(node->content_attributes->form_control_data->has_datalist,
                  expected_has_datalist);
        EXPECT_EQ(
            node->content_attributes->form_control_data->aria_autocomplete,
            expected_aria_autocomplete);
      };

  expect_form_control("#datalist-input",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/true, std::nullopt);
  expect_form_control("#missing-datalist",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#non-datalist-list",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#password-datalist",
                      mojom::blink::FormControlType::kInputPassword,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#range-datalist",
                      mojom::blink::FormControlType::kInputRange,
                      /*expected_has_datalist=*/true, std::nullopt);
  expect_form_control("#number-autocomplete",
                      mojom::blink::FormControlType::kInputNumber,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kList);
  expect_form_control("#aria-inline", mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false,
                      AriaAutocomplete::kInline);
  expect_form_control("#aria-list", mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kList);
  expect_form_control("#aria-both", mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kBoth);
  expect_form_control("#aria-none", mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kNone);
  expect_form_control("#aria-invalid",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#aria-whitespace",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#button-autocomplete",
                      mojom::blink::FormControlType::kInputButton,
                      /*expected_has_datalist=*/false, std::nullopt);
  expect_form_control("#textarea-both",
                      mojom::blink::FormControlType::kTextArea,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kBoth);
  expect_form_control("#aria-textbox",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, AriaAutocomplete::kList);
  expect_form_control(
      "#aria-searchbox", mojom::blink::FormControlType::kInputSearch,
      /*expected_has_datalist=*/false, AriaAutocomplete::kInline);
  // Non-native role="combobox" maps to kComboBoxGrouping and is emitted as a
  // container rather than a form control in Blink.
  const auto* aria_combobox = FindNodeBySelector("#aria-combobox");
  ASSERT_TRUE(aria_combobox);
  CheckContainerNode(*aria_combobox);
  EXPECT_EQ(aria_combobox->content_attributes->aria_role,
            ax::mojom::blink::Role::kComboBoxGrouping);
  EXPECT_FALSE(aria_combobox->content_attributes->form_control_data);
  expect_form_control("#aria-checkbox",
                      mojom::blink::FormControlType::kInputCheckbox,
                      /*expected_has_datalist=*/false, std::nullopt);

  // Key-event listeners must remain distinct from explicit datalist/ARIA
  // autocomplete metadata.
  expect_form_control("#key-listener",
                      mojom::blink::FormControlType::kInputText,
                      /*expected_has_datalist=*/false, std::nullopt);
  const auto* key_listener = FindNodeBySelector("#key-listener");
  ASSERT_TRUE(key_listener);
  ASSERT_TRUE(key_listener->content_attributes->node_interaction_info);
  EXPECT_THAT(key_listener->content_attributes->node_interaction_info
                  ->clickability_reasons,
              testing::Contains(
                  mojom::blink::AIPageContentClickabilityReason::kKeyEvents));
}

TEST_F(AIPageContentAgentTest, FrameDefaultLineHeightUsesCssPixels) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='font-size: 10px; line-height: 24px; zoom: 2'>"
      "<body>"
      // CSS zoom scales layout values internally, so this verifies APC reports
      // the author-facing CSS px value rather than the zoomed layout value.
      "  <input id='input' type='text' "
      "style='font-size: 10px'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto* input = FindNodeBySelector("#input");
  ASSERT_TRUE(input);
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  // The default line height is frame data because popups are frame-owned.
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 24u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightFallsBackWithoutDocumentElementLayoutObject) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='display: none'>"
      "<body>"
      // The <html> element has no LayoutObject when it is display:none.
      // APC should still emit frame data instead of crashing the renderer.
      "  <input id='input' type='text'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  // Without a <html> LayoutObject, APC uses a fixed fallback row size.
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 12u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightFallsBackWithoutDocumentElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html>"
      "<body>"
      "  <input id='input' type='text'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  ASSERT_TRUE(document->documentElement());
  // APC can still serialize from the frame LayoutView after script removes
  // the document element, but no author line-height source remains.
  document->documentElement()->remove();

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 12u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightAvoidsColdFontLoadForNormalLineHeight) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='font-family: Ahem; font-size: 10px; zoom: 2'>"
      "<body style='font-family: sans-serif'>hello</body></html>",
      url_test_helpers::ToKURL("http://foobar.com"));
  LoadAhem();

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 12u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightLoadsPrimaryFontWhenFeatureDisabled) {
  ScopedAIPageContentAvoidColdFontLoadForLineHeightForTest disable_feature(
      false);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='font-family: Ahem; font-size: 10px'>"
      "<body style='font-family: sans-serif'>hello</body></html>",
      url_test_helpers::ToKURL("http://foobar.com"));
  LoadAhem();

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 10u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightUsesCachedPrimaryFontWhenLoaded) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='font-family: Ahem; font-size: 10px'><body>hello</body>"
      "</html>",
      url_test_helpers::ToKURL("http://foobar.com"));
  LoadAhem();

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 10u);
}

TEST_F(AIPageContentAgentTest,
       FrameDefaultLineHeightPreservesExplicitLineHeightWithFeatureEnabled) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<html style='font-size: 10px; line-height: 150%; zoom: 2'>"
      "<body>hello</body></html>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  ASSERT_TRUE(Content()->frame_data);
  EXPECT_EQ(Content()->frame_data->default_line_height_px, 15u);
}

TEST_F(AIPageContentAgentTest, AriaCheckedDoesNotOverrideNativeCheckbox) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <input id='native' type='checkbox' checked aria-checked='false'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Native checked state must remain authoritative over aria-checked, matching
  // the HTML-AAM rule that ARIA must not override strong native semantics.
  GetAIPageContent();

  const auto* native_checkbox = FindNodeBySelector("#native");
  ASSERT_TRUE(native_checkbox);
  CheckFormControlNode(*native_checkbox,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_TRUE(
      native_checkbox->content_attributes->form_control_data->is_checked);
}

TEST_F(AIPageContentAgentTest, FormWithSelect) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form name='myform'>"
      "    <select name='LI'>"
      "      <option value='Lorem'>Lorem Text</option>"
      "      <option value='Ipsum'>Ipsum Text</option>"
      "    </select>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(
      *helper_.LocalMainFrame()->GetFrame()->GetDocument());
  ASSERT_TRUE(agent);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.content_attributes->form_data->form_name, "myform");
  EXPECT_EQ(form.children_nodes.size(), 1u);

  const auto& select = *form.children_nodes[0];
  CheckFormControlNode(select, mojom::blink::FormControlType::kSelectOne);
  EXPECT_EQ(select.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);

  const auto& select_options =
      select.content_attributes->form_control_data->select_options;
  ASSERT_EQ(select_options.size(), 2u);

  EXPECT_EQ(select_options[0]->value, "Lorem");
  EXPECT_EQ(select_options[0]->text, "Lorem Text");
  EXPECT_TRUE(select_options[0]->is_selected);

  EXPECT_EQ(select_options[1]->value, "Ipsum");
  EXPECT_EQ(select_options[1]->text, "Ipsum Text");
  EXPECT_FALSE(select_options[1]->is_selected);

  EXPECT_EQ(select.children_nodes.size(), 1u);
  CheckTextNode(*select.children_nodes[0], "Lorem Text");
}

TEST_F(AIPageContentAgentTest, FormWithCheckbox) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form name='vehicles'>"
      "    <input type='checkbox' id='vehicle1' name='vehicle1' value='Bike'>"
      "    <label for='vehicle1'>I have a bike</label><br>"
      "    <input type='checkbox' id='vehicle2' name='vehicle2' checked>"
      "    <label for='vehicle2'>I have a car</label><br>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(
      *helper_.LocalMainFrame()->GetFrame()->GetDocument());
  ASSERT_TRUE(agent);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.content_attributes->form_data->form_name, "vehicles");
  EXPECT_EQ(form.children_nodes.size(), 8u);

  const auto& checkbox1 = *form.children_nodes[0];
  CheckFormControlNode(checkbox1,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_EQ(checkbox1.content_attributes->form_control_data->field_name,
            "vehicle1");
  EXPECT_EQ(checkbox1.content_attributes->form_control_data->field_value,
            nullptr);
  EXPECT_FALSE(checkbox1.content_attributes->form_control_data->is_checked);
  EXPECT_EQ(checkbox1.children_nodes.size(), 0u);

  CheckTextNode(*form.children_nodes[1], " ");
  CheckLabelWithText(*form.children_nodes[2], "I have a bike");
  CheckTextNode(*form.children_nodes[3], "\n");

  const auto& checkbox2 = *form.children_nodes[4];
  CheckFormControlNode(checkbox2,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_EQ(checkbox2.content_attributes->form_control_data->field_name,
            "vehicle2");
  EXPECT_EQ(checkbox2.content_attributes->form_control_data->field_value,
            nullptr);
  EXPECT_TRUE(checkbox2.content_attributes->form_control_data->is_checked);
  EXPECT_EQ(checkbox2.children_nodes.size(), 0u);

  CheckTextNode(*form.children_nodes[5], " ");
  CheckLabelWithText(*form.children_nodes[6], "I have a car");
  CheckTextNode(*form.children_nodes[7], "\n");
}

TEST_F(AIPageContentAgentTest, FormWithRadio) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form name='vehicles'>"
      "    <input type='radio' id='vehicle1' name='vehicle1' value='Bike'>"
      "    <label for='vehicle1'>I have a bike</label><br>"
      "    <input type='radio' id='vehicle2' name='vehicle2' checked>"
      "    <label for='vehicle2'>I have a car</label><br>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(
      *helper_.LocalMainFrame()->GetFrame()->GetDocument());
  ASSERT_TRUE(agent);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.content_attributes->form_data->form_name, "vehicles");
  EXPECT_EQ(form.children_nodes.size(), 8u);

  const auto& radio1 = *form.children_nodes[0];
  CheckFormControlNode(radio1, mojom::blink::FormControlType::kInputRadio);
  EXPECT_EQ(radio1.content_attributes->form_control_data->field_name,
            "vehicle1");
  EXPECT_EQ(radio1.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(radio1.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_FALSE(radio1.content_attributes->form_control_data->is_checked);
  EXPECT_EQ(radio1.children_nodes.size(), 0u);

  CheckTextNode(*form.children_nodes[1], " ");
  CheckLabelWithText(*form.children_nodes[2], "I have a bike");
  CheckTextNode(*form.children_nodes[3], "\n");

  const auto& radio2 = *form.children_nodes[4];
  CheckFormControlNode(radio2, mojom::blink::FormControlType::kInputRadio);
  EXPECT_EQ(radio2.content_attributes->form_control_data->field_name,
            "vehicle2");
  EXPECT_EQ(radio2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_TRUE(radio2.content_attributes->form_control_data->is_checked);
  EXPECT_EQ(radio2.children_nodes.size(), 0u);

  CheckTextNode(*form.children_nodes[5], " ");
  CheckLabelWithText(*form.children_nodes[6], "I have a car");
  CheckTextNode(*form.children_nodes[7], "\n");
}

TEST_F(AIPageContentAgentTest, FormWithPassword) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='pwd' type='password' name='Enter password' "
      "value='mypassword'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(
      *helper_.LocalMainFrame()->GetFrame()->GetDocument());
  ASSERT_TRUE(agent);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.children_nodes.size(), 1u);

  const auto& password = *form.children_nodes[0];
  CheckFormControlNode(password, mojom::blink::FormControlType::kInputPassword);
  EXPECT_EQ(password.content_attributes->form_control_data->field_name,
            "Enter password");
  EXPECT_EQ(password.content_attributes->form_control_data->field_value,
            nullptr);
  EXPECT_EQ(password.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_EQ(password.children_nodes.size(), 0u);

  // Now reveal the password (simulating clicking the eye icon)
  // This mimics JavaScript: passwordInput.type = 'text';
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("pwd")));
  ASSERT_TRUE(input_element);
  input_element->setType(AtomicString("text"));

  // Ensure the DOM is updated
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Get AI page content again - password should still be hidden
  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  EXPECT_EQ(root2.children_nodes.size(), 1u);

  const auto& form2 = *root2.children_nodes[0];
  EXPECT_EQ(form2.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form2.children_nodes.size(), 1u);

  const auto& revealed_password = *form2.children_nodes[0];
  CheckFormControlNode(revealed_password,
                       mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(revealed_password.content_attributes->form_control_data->field_name,
            "Enter password");
  // Even though the password is revealed, the value should still be hidden
  // because HasBeenBeenPasswordField() is true.
  EXPECT_EQ(
      revealed_password.content_attributes->form_control_data->field_value,
      nullptr);
  EXPECT_EQ(revealed_password.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_EQ(revealed_password.children_nodes.size(), 0u);

  input_element->SetValue("");

  // Ensure the DOM is updated
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Get AI page content again - empty passwords are unredacted.
  GetAIPageContent();

  const auto& root3 = ContentRootNode();
  EXPECT_EQ(root3.children_nodes.size(), 1u);

  const auto& form3 = *root3.children_nodes[0];
  EXPECT_EQ(form3.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form3.children_nodes.size(), 1u);

  const auto& empty_password = *form3.children_nodes[0];
  CheckFormControlNode(empty_password,
                       mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(empty_password.content_attributes->form_control_data->field_name,
            "Enter password");
  EXPECT_EQ(empty_password.content_attributes->form_control_data->field_value,
            "");
  EXPECT_EQ(empty_password.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kUnredacted_EmptyPassword);
  EXPECT_EQ(empty_password.children_nodes.size(), 1u);
}

TEST_F(AIPageContentAgentTest, FormWithWebkitTextSecurityRedactsAndPersists) {
  // This test covers a common custom-password pattern where authors use
  // `-webkit-text-security` on a normal <input type="text"> to visually mask
  // the value without using <input type="password">.
  //
  // Acceptance criteria:
  // - The value is redacted when `-webkit-text-security` is not `none`.
  // - After the style is removed (simulating JS toggling the masking), the
  //   value remains redacted for subsequent extractions.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='masked' type='text' name='Enter secret' "
      "style='-webkit-text-security: disc;' value='supersecret'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_name,
            "Enter secret");
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);

  // Now remove the masking style (simulating a "show password" eye icon).
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("masked")));
  ASSERT_TRUE(input_element);
  input_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("-webkit-text-security: none;"));

  // Ensure the DOM is updated.
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Extract again: the field should remain redacted since it was previously
  // classified as password-like.
  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
}

TEST_F(AIPageContentAgentTest, FormWithMaskedValuePatternRedactsAndPersists) {
  // Some custom controls implement password-style masking in JavaScript by
  // writing a value that contains mostly mask characters (e.g. bullets) while
  // revealing the last typed character.
  //
  // Acceptance criteria:
  // - A masked-value pattern is treated as password-like and redacted.
  // - After the value is changed to an unmasked string, the field remains
  //   redacted for subsequent extractions.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='jsmasked' type='text' name='Enter secret' "
      "value='&#8226;&#8226;&#8226;&#8226;a'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);

  // Now set an unmasked value; the field should remain redacted since it was
  // previously classified as password-like.
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("jsmasked")));
  ASSERT_TRUE(input_element);
  input_element->SetValue("notmaskedanymore");

  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field2.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);
}

TEST_F(AIPageContentAgentTest, FormWithAllMaskCharactersRedacts) {
  // Some custom controls always fully mask the value, never revealing a
  // character (e.g. "•••••"). This should still be treated as password-like.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='jsmasked' type='text' name='Enter secret' "
      "value='&#8226;&#8226;&#8226;&#8226;&#8226;'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);
}

TEST_F(AIPageContentAgentTest, FormWithMaskedValuePatternWithSpaceNotRedacted) {
  // Guardrail: if the value contains whitespace, treat it as non-password-like.
  // A common rich-text pattern is a bullet used as a list marker.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='maybe' type='text' name='Enter secret' "
      "value='&#8226;&#8226; secret'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_NE(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
}

TEST_F(AIPageContentAgentTest, FormWithEarlyJSMaskedValueRedacts) {
  // Guard against leaking initial characters as the user types into a custom
  // JS-masked password field. Some implementations show "•b" for a 2-character
  // password while the last typed character remains visible.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='early' type='text' name='Enter secret' value='&#8226;b'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);
}

TEST_F(AIPageContentAgentTest, CustomPasswordJSBecomesEmptyThenRedactsAgain) {
  // Regression coverage: once a field is classified as a JS custom password
  // field, it stays classified even if the value becomes empty and later
  // becomes non-empty again.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='js' type='text' name='Enter secret' "
      "value='&#8226;&#8226;&#8226;&#8226;a'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);
  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("js")));
  ASSERT_TRUE(input_element);
  input_element->SetValue("");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, "");
  EXPECT_EQ(
      field2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kUnredacted_EmptyCustomPassword);

  input_element->SetValue("notmaskedanymore");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root3 = ContentRootNode();
  ASSERT_EQ(root3.children_nodes.size(), 1u);
  const auto& form3 = *root3.children_nodes[0];
  ASSERT_EQ(form3.children_nodes.size(), 1u);
  const auto& field3 = *form3.children_nodes[0];
  CheckFormControlNode(field3, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field3.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field3.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);
}

TEST_F(AIPageContentAgentTest, CustomPasswordJSPlainTextThenMaskedAgain) {
  // Regression coverage: a JS custom password field may temporarily replace its
  // value with plain text (e.g. "show password") and later resume masking. The
  // value must remain redacted throughout.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='js' type='text' name='Enter secret' "
      "value='&#8226;&#8226;&#8226;&#8226;a'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("js")));
  ASSERT_TRUE(input_element);

  GetAIPageContent();

  input_element->SetValue("plain-text-temporary");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field2.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);

  input_element->SetValue(String::FromUtf8("••••z"));
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root3 = ContentRootNode();
  ASSERT_EQ(root3.children_nodes.size(), 1u);
  const auto& form3 = *root3.children_nodes[0];
  ASSERT_EQ(form3.children_nodes.size(), 1u);
  const auto& field3 = *form3.children_nodes[0];
  CheckFormControlNode(field3, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field3.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(field3.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_JS);
}

TEST_F(AIPageContentAgentTest, CustomPasswordCSSBecomesEmptyThenRedactsAgain) {
  // Regression coverage: once a field is classified as a CSS custom password
  // field, it stays classified even if the value becomes empty and later
  // becomes non-empty again.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='css' type='text' name='Enter secret' "
      "style='-webkit-text-security: disc;' value='supersecret'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);
  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("css")));
  ASSERT_TRUE(input_element);
  input_element->SetValue("");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, "");
  EXPECT_EQ(
      field2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kUnredacted_EmptyCustomPassword);

  input_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("-webkit-text-security: none;"));
  input_element->SetValue("plain-text-temporary");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root3 = ContentRootNode();
  ASSERT_EQ(root3.children_nodes.size(), 1u);
  const auto& form3 = *root3.children_nodes[0];
  ASSERT_EQ(form3.children_nodes.size(), 1u);
  const auto& field3 = *form3.children_nodes[0];
  CheckFormControlNode(field3, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field3.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field3.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
}

TEST_F(AIPageContentAgentTest, CustomPasswordCSSPlainTextThenMaskedAgain) {
  // Regression coverage: a CSS custom password field may temporarily disable
  // masking (e.g. "show password") and later re-enable it. The value must
  // remain redacted throughout.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='css' type='text' name='Enter secret' "
      "style='-webkit-text-security: disc;' value='supersecret'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("css")));
  ASSERT_TRUE(input_element);

  GetAIPageContent();

  input_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("-webkit-text-security: none;"));
  input_element->SetValue("plain-text-temporary");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);

  input_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("-webkit-text-security: disc;"));
  input_element->SetValue("supersecret2");
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root3 = ContentRootNode();
  ASSERT_EQ(root3.children_nodes.size(), 1u);
  const auto& form3 = *root3.children_nodes[0];
  ASSERT_EQ(form3.children_nodes.size(), 1u);
  const auto& field3 = *form3.children_nodes[0];
  CheckFormControlNode(field3, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field3.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field3.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
}

TEST_F(
    AIPageContentAgentTest,
    DISABLED_ContentEditableWithMaskedValuePatternSingleLineRedactsAndPersists) {
  // TODO(crbug.com/480179556): Treat contenteditable as a form control (or add
  // a first-class editable field node) so we can attach structured redaction
  // decisions and consistently skip editor/shadow subtrees for password-like
  // contenteditables. This test covers a custom password control implemented
  // with a contenteditable element. A common JS approach is to write mask
  // characters (e.g. bullets) and reveal only the most recently typed
  // character.
  //
  // Acceptance criteria:
  // - The extracted content does not include the masked string.
  // - After the field has been classified as password-like, it stays redacted
  //   even if the page later writes an unmasked value.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='ce' "
      "contenteditable='true'>&#8226;&#8226;&#8226;&#8226;a</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* editable =
      To<HTMLElement>(document->getElementById(AtomicString("ce")));
  ASSERT_TRUE(editable);
  ASSERT_TRUE(IsRichlyEditable(*editable));
  ASSERT_EQ(RootEditableElement(*editable), editable);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_FALSE(TreeContainsTextSubstring(root, "a"));

  editable->setInnerText("notmaskedanymore");

  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto& root2 = ContentRootNode();
  EXPECT_FALSE(TreeContainsTextSubstring(root2, "notmaskedanymore"));
}

TEST_F(
    AIPageContentAgentTest,
    DISABLED_ContentEditableMultilineWithBulletIsNotClassifiedAsCustomPassword) {
  // TODO(crbug.com/480179556): When adding contenteditable custom password
  // redaction, keep a single-line guardrail to avoid false positives for rich
  // text editors. Guardrail against false positives: rich text editors often
  // use bullet characters (•) as list markers in normal prose, and we must not
  // treat these as password-like fields. We require contenteditable masking
  // heuristics to apply only to single-line fields.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='editor' contenteditable='true'>"
      "    <div>&#8226; item</div>"
      "    <div>more</div>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_TRUE(TreeContainsTextSubstring(root, "item"));
  EXPECT_TRUE(TreeContainsTextSubstring(root, "more"));
}

TEST_F(AIPageContentAgentTest, InteractiveElementsTextArea) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <textarea>text</textarea>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& text_area = *root.children_nodes[0];
  CheckFormControlNode(text_area, mojom::blink::FormControlType::kTextArea);
  EXPECT_EQ(text_area.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  CheckHitTestableAndInteractive(text_area,
                                 {ClickabilityReason::kClickableControl});

  // Text area uses a UA shadow DOM internally to create an editable box.
  const auto& shadow_div = *text_area.children_nodes[0];
  EXPECT_EQ(shadow_div.children_nodes.size(), 1u);
  CheckContainerNode(shadow_div);
  CheckHitTestableAndInteractive(shadow_div, {ClickabilityReason::kEditable});

  EXPECT_EQ(shadow_div.children_nodes.size(), 1u);
  const auto& text_area_text = *shadow_div.children_nodes[0];
  CheckTextNode(text_area_text, "text");
  CheckHitTestableButNotInteractive(text_area_text);
}

TEST_F(AIPageContentAgentTest, InteractiveElementsButton) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button>button</button>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& button = *root.children_nodes[0];
  CheckFormControlNode(button, mojom::blink::FormControlType::kButtonSubmit);
  EXPECT_EQ(button.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  CheckHitTestableAndInteractive(button,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kHoverPseudoClass});
  EXPECT_TRUE(button.content_attributes->node_interaction_info->is_focusable);

  ASSERT_EQ(button.children_nodes.size(), 1u);
  const auto& button_text = *button.children_nodes[0];
  CheckTextNode(button_text, "button");
  EXPECT_TRUE(button_text.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(button_text);
}

TEST_F(AIPageContentAgentTest, InteractiveElementsResizableDiv) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    div {"
      "      resize: both;"
      "      overflow: auto;"
      "      border: 1px solid black;"
      "      width: 200px;"
      "    }"
      "  </style>"
      "  <div>resize</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& resize = *ContentRootNode().children_nodes[0];
  CheckContainerNode(resize);
  ASSERT_TRUE(resize.content_attributes->node_interaction_info);
  EXPECT_FALSE(resize.content_attributes->node_interaction_info->scroller_info);
  CheckHitTestableButNotInteractive(resize);

  ASSERT_EQ(resize.children_nodes.size(), 1u);
  const auto& resize_text = *resize.children_nodes[0];
  CheckTextNode(resize_text, "resize");
  EXPECT_TRUE(resize_text.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(resize_text);
}

TEST_F(AIPageContentAgentTest, Selection) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='p1'>Paragraph 1</p>"
      "  <p id='p2'>Paragraph 2</p>"
      "  <p id='p3'>Paragraph 3</p>"
      "  <script>"
      "    const p1 = document.getElementById('p1');"
      "    const p2 = document.getElementById('p2');"
      "    const range = new Range();"
      "    range.setStart(p1.childNodes[0], 10);"
      "    range.setEnd(p2.childNodes[0], 9);"
      "    const selection = window.getSelection();"
      "    selection.removeAllRanges();"
      "    selection.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 3u);

  const auto& paragraph1 = *root.children_nodes[0];
  CheckTextNode(*paragraph1.children_nodes[0], "Paragraph 1");

  const auto& paragraph2 = *root.children_nodes[1];
  CheckTextNode(*paragraph2.children_nodes[0], "Paragraph 2");

  const auto& paragraph3 = *root.children_nodes[2];
  CheckTextNode(*paragraph3.children_nodes[0], "Paragraph 3");

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  const auto& selection = *frame_interaction_info->selection;
  EXPECT_EQ(selection.selected_text, "1\n\nParagraph");
  EXPECT_EQ(selection.start_dom_node_id,
            paragraph1.children_nodes[0]->content_attributes->dom_node_id);
  EXPECT_EQ(selection.end_dom_node_id,
            paragraph2.children_nodes[0]->content_attributes->dom_node_id);
  EXPECT_EQ(selection.start_offset, 10);
  EXPECT_EQ(selection.end_offset, 9);
}

TEST_F(AIPageContentAgentTest, SelectionFromEditContext) {
  // Editors using EditContext may keep their selection out of the DOM. A
  // backwards selection is returned in order.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='editor'></div>"
      "  <script>"
      "    const editor = document.getElementById('editor');"
      "    editor.editContext = new EditContext("
      "        {text: 'Hello world', selectionStart: 11, selectionEnd: 6});"
      "    editor.focus();"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  const auto& selection = *frame_interaction_info->selection;
  EXPECT_EQ(selection.selected_text, "world");
  const DOMNodeId editor_id = DOMNodeIds::IdForNode(
      helper_.LocalMainFrame()->GetFrame()->GetDocument()->getElementById(
          AtomicString("editor")));
  EXPECT_EQ(selection.start_dom_node_id, editor_id);
  EXPECT_EQ(selection.end_dom_node_id, editor_id);
  EXPECT_EQ(selection.start_offset, 6);
  EXPECT_EQ(selection.end_offset, 11);
}

TEST_F(AIPageContentAgentTest, SelectionFromInvalidatedEditContext) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body data-requests="0">
          <div id="editor"></div>
          <script>
            const editor = document.getElementById('editor');
            const ec = new EditContext({
              text: '_',
              selectionStart: 1,
              selectionEnd: 1,
            });
            editor.editContext = ec;
            ec.addEventListener('contextrequest', () => {
              document.body.dataset.requests =
                  String(Number(document.body.dataset.requests) + 1);
              ec.updateText(0, ec.text.length, 'Hello world');
              ec.updateSelection(6, 11);
            });
            editor.focus();
            ec.invalidate();
          </script>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* doc = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  {
    ScopedEditContextOnDemandForTest disabled(false);
    GetAIPageContent();
    EXPECT_FALSE(Content()->frame_data->frame_interaction_info->selection);
    EXPECT_EQ("0", doc->body()->getAttribute(AtomicString("data-requests")));
  }

  GetAIPageContent();
  EXPECT_EQ("1", doc->body()->getAttribute(AtomicString("data-requests")));

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  const auto& selection = *frame_interaction_info->selection;
  EXPECT_EQ(selection.selected_text, "world");
  const DOMNodeId editor_id =
      DOMNodeIds::IdForNode(doc->getElementById(AtomicString("editor")));
  EXPECT_EQ(selection.start_dom_node_id, editor_id);
  EXPECT_EQ(selection.end_dom_node_id, editor_id);
  EXPECT_EQ(selection.start_offset, 6);
  EXPECT_EQ(selection.end_offset, 11);
}

TEST_F(AIPageContentAgentTest,
       ContextRequestDetachingChildIframePreservesSiblingAndNestedExtraction) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <iframe id="f1" srcdoc="<div id='ed1'></div>"></iframe>
          <iframe id="f2" srcdoc="<p>Sibling frame text</p><iframe id='nested' srcdoc='<div id=&quot;ed2&quot;></div>'></iframe>"></iframe>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));
  test::RunPendingTasks();
  test::RunPendingTasks();

  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    const f2 = document.getElementById('f2');
    const nested = f2.contentDocument.getElementById('nested');
    const ed2 = nested.contentDocument.getElementById('ed2');
    const ec2 = new nested.contentWindow.EditContext({
      text: '_',
      selectionStart: 1,
      selectionEnd: 1,
    });
    ed2.editContext = ec2;
    ec2.addEventListener('contextrequest', () => {
      ec2.updateText(0, ec2.text.length, 'Nested text');
      ec2.updateSelection(0, 6);
    });
    ec2.invalidate();

    const f1 = document.getElementById('f1');
    const ed1 = f1.contentDocument.getElementById('ed1');
    const ec1 = new f1.contentWindow.EditContext({text: '_'});
    ed1.editContext = ec1;
    ec1.addEventListener('contextrequest', () => {
      f1.remove();
      nested.focus();
      ed2.focus();
    });
    f1.focus();
    ed1.focus();
    ec1.invalidate();
  )JS"));

  GetAIPageContent();
  EXPECT_TRUE(
      TreeContainsTextSubstring(ContentRootNode(), "Sibling frame text"));
  ASSERT_EQ(ContentRootNode().children_nodes.size(), 1u);
  const auto& f2_node = *ContentRootNode().children_nodes[0];
  CheckIframeNode(f2_node);
  ASSERT_EQ(f2_node.children_nodes.size(), 1u);
  ASSERT_EQ(f2_node.children_nodes[0]->children_nodes.size(), 2u);
  const auto& nested_node = *f2_node.children_nodes[0]->children_nodes[1];
  CheckIframeNode(nested_node);
  ASSERT_TRUE(nested_node.content_attributes->iframe_data->content);
  const auto& nested_frame_data = *nested_node.content_attributes->iframe_data
                                       ->content->get_local_frame_data();
  ASSERT_TRUE(nested_frame_data.frame_interaction_info->selection);
  EXPECT_EQ(nested_frame_data.frame_interaction_info->selection->selected_text,
            "Nested");
}

TEST_F(AIPageContentAgentTest,
       ContextRequestInCrossSiteIframeRespectsSameSiteFilter) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <iframe id="cross" sandbox="allow-scripts" srcdoc="<body data-requests='0'><div id='ed'></div><script>
            const ed = document.getElementById('ed');
            const ec = new EditContext({
              text: '_',
              selectionStart: 1,
              selectionEnd: 1,
            });
            ed.editContext = ec;
            ec.addEventListener('contextrequest', () => {
              document.body.dataset.requests =
                  String(Number(document.body.dataset.requests) + 1);
              ec.updateText(0, ec.text.length, 'Cross-site text');
              ec.updateSelection(0, 10);
            });
            ec.invalidate();
          </script></body>"></iframe>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));
  test::RunPendingTasks();

  auto* iframe = To<HTMLIFrameElement>(
      helper_.LocalMainFrame()->GetFrame()->GetDocument()->getElementById(
          AtomicString("cross")));
  ASSERT_TRUE(iframe);
  auto* cross_frame = To<LocalFrame>(iframe->ContentFrame());
  ASSERT_TRUE(cross_frame);
  Document* cross_doc = cross_frame->GetDocument();
  ASSERT_TRUE(cross_doc);
  Element* cross_ed = cross_doc->getElementById(AtomicString("ed"));
  ASSERT_TRUE(cross_ed);
  cross_ed->Focus(FocusParams(FocusTrigger::kUserGesture));
  ASSERT_EQ(cross_doc->FocusedElement(), cross_ed);

  // When `include_same_site_only` is true, the sandboxed opaque-origin iframe
  // is redacted as cross-site, so `contextrequest` must not be fired.
  auto same_site_options = GetAIPageContentOptionsForTest();
  same_site_options->include_same_site_only = true;
  GetAIPageContent(std::move(same_site_options));
  EXPECT_EQ("0",
            cross_doc->body()->getAttribute(AtomicString("data-requests")));
  ASSERT_EQ(ContentRootNode().children_nodes.size(), 1u);
  const auto& redacted_node = *ContentRootNode().children_nodes[0];
  CheckIframeNode(redacted_node);
  ASSERT_TRUE(redacted_node.content_attributes->iframe_data->content
                  ->is_redacted_frame_metadata());

  // When `include_same_site_only` is false, the iframe is extracted and its
  // active EditContext receives `contextrequest`.
  auto all_frames_options = GetAIPageContentOptionsForTest();
  all_frames_options->include_same_site_only = false;
  GetAIPageContent(std::move(all_frames_options));
  EXPECT_EQ("1",
            cross_doc->body()->getAttribute(AtomicString("data-requests")));
  ASSERT_EQ(ContentRootNode().children_nodes.size(), 1u);
  const auto& extracted_node = *ContentRootNode().children_nodes[0];
  CheckIframeNode(extracted_node);
  const auto& cross_frame_data = *extracted_node.content_attributes->iframe_data
                                      ->content->get_local_frame_data();
  ASSERT_TRUE(cross_frame_data.frame_interaction_info->selection);
  EXPECT_EQ(cross_frame_data.frame_interaction_info->selection->selected_text,
            "Cross-site");
}

TEST_F(AIPageContentAgentTest, ContextRequestDetachingRootFrameReturnsNullptr) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <iframe id="f1" srcdoc="<div id='ed'></div>"></iframe>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));
  test::RunPendingTasks();

  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    const f1 = document.getElementById('f1');
    const ed = f1.contentDocument.getElementById('ed');
    const ec = new f1.contentWindow.EditContext({text: '_'});
    ed.editContext = ec;
    ec.addEventListener('contextrequest', () => {
      f1.remove();
    });
    f1.focus();
    ed.focus();
    ec.invalidate();
  )JS"));

  auto* iframe = To<HTMLIFrameElement>(
      helper_.LocalMainFrame()->GetFrame()->GetDocument()->getElementById(
          AtomicString("f1")));
  ASSERT_TRUE(iframe);
  Document* child_document = iframe->contentDocument();
  ASSERT_TRUE(child_document);
  auto* agent = AIPageContentAgent::GetOrCreateForTesting(*child_document);
  ASSERT_TRUE(agent);

  // Removing `f1` synchronously detaches `child_document` during
  // `CleanContextIfNeeded()`, so `ContentBuilder::Build()` bails out with
  // `nullptr` instead of extracting a detached `Document`.
  mojom::blink::AIPageContentPtr content =
      agent->GetAIPageContentInternal(*GetAIPageContentOptionsForTest());
  EXPECT_FALSE(content);
}

TEST_F(AIPageContentAgentTest, EditContextSelectionPreferredOverDOMSelection) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='dom'>DOM text</p>"
      "  <div id='editor'></div>"
      "  <script>"
      "    const editor = document.getElementById('editor');"
      "    editor.editContext = new EditContext("
      "        {text: 'Hello world', selectionStart: 6, selectionEnd: 11});"
      "    editor.focus();"
      "    const text = document.getElementById('dom').firstChild;"
      "    getSelection().setBaseAndExtent(text, 0, text, 3);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  EXPECT_EQ(frame_interaction_info->selection->selected_text, "world");
}

TEST_F(AIPageContentAgentTest, DOMSelectionUsedWhenEditContextSelectionEmpty) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='dom'>DOM text</p>"
      "  <div id='editor'></div>"
      "  <script>"
      "    const editor = document.getElementById('editor');"
      "    editor.editContext = new EditContext("
      "        {text: 'Hello world', selectionStart: 5, selectionEnd: 5});"
      "    editor.focus();"
      "    const text = document.getElementById('dom').firstChild;"
      "    getSelection().setBaseAndExtent(text, 0, text, 3);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  EXPECT_EQ(frame_interaction_info->selection->selected_text, "DOM");
}

TEST_F(AIPageContentAgentTest, SelectionInIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <iframe srcdoc='"
      "    <p id=\"p1\">Paragraph 1</p>"
      "    <p id=\"p2\">Paragraph 2</p>"
      "    <p id=\"p3\">Paragraph 3</p>"
      "    <script>"
      "      const p1 = document.getElementById(\"p1\");"
      "      const p2 = document.getElementById(\"p2\");"
      "      const range = new Range();"
      "      range.setStart(p1.childNodes[0], 10);"
      "      range.setEnd(p2.childNodes[0], 9);"
      "      const selection = window.getSelection();"
      "      selection.removeAllRanges();"
      "      selection.addRange(range);"
      "    </script>"
      "  '></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe = *root.children_nodes[0];
  CheckIframeNode(iframe);
  EXPECT_EQ(iframe.children_nodes.size(), 1u);

  const auto& iframe_root = *iframe.children_nodes[0];
  CheckRootNode(iframe_root);
  EXPECT_EQ(iframe_root.children_nodes.size(), 3u);

  const auto& paragraph1 = *iframe_root.children_nodes[0];
  CheckTextNode(*paragraph1.children_nodes[0], "Paragraph 1");

  const auto& paragraph2 = *iframe_root.children_nodes[1];
  CheckTextNode(*paragraph2.children_nodes[0], "Paragraph 2");

  const auto& paragraph3 = *iframe_root.children_nodes[2];
  CheckTextNode(*paragraph3.children_nodes[0], "Paragraph 3");

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_FALSE(frame_interaction_info->selection);

  EXPECT_TRUE(iframe.content_attributes->iframe_data->content);
  const auto& iframe_interaction_info =
      iframe.content_attributes->iframe_data->content->get_local_frame_data()
          ->frame_interaction_info;
  ASSERT_TRUE(iframe_interaction_info->selection);
  const auto& selection = *iframe_interaction_info->selection;
  EXPECT_EQ(selection.selected_text, "1\n\nParagraph");
  EXPECT_EQ(selection.start_dom_node_id,
            paragraph1.children_nodes[0]->content_attributes->dom_node_id);
  EXPECT_EQ(selection.end_dom_node_id,
            paragraph2.children_nodes[0]->content_attributes->dom_node_id);
  EXPECT_EQ(selection.start_offset, 10);
  EXPECT_EQ(selection.end_offset, 9);
}

TEST_F(AIPageContentAgentTest, Focus) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button id='button'>button</button>"
      "  <script>"
      "    const button = document.getElementById('button');"
      "    button.focus();"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& button = *root.children_nodes[0];
  const auto& page_interaction_info = Content()->page_interaction_info;
  EXPECT_EQ(page_interaction_info->focused_dom_node_id,
            button.content_attributes->dom_node_id);

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  EXPECT_EQ(frame_interaction_info->focused_dom_node_id,
            button.content_attributes->dom_node_id);
}

TEST_F(AIPageContentAgentTest, AccessibilityFocus) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    #button1 {"
      "      position: absolute;"
      "      top: -10px;"
      "      left: -20px;"
      "      width: 30px;"
      "      height: 40px;"
      "    }"
      "  </style>"
      "  <button id='button1'>button1</button>"
      "  <div id='div2'>div2</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Enable accessibility.
  ui::AXMode ax_mode = ui::kAXModeComplete;
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto context = std::make_unique<AXContext>(*document, ax_mode);
  EXPECT_TRUE(document->ExistingAXObjectCache());
  auto* ax_object_cache =
      To<AXObjectCacheImpl>(document->ExistingAXObjectCache());
  EXPECT_EQ(ax_mode, ax_object_cache->GetAXMode());
  ax_object_cache->UpdateAXForAllDocuments();

  // Set accessibility focus to the button.
  auto* button_element = document->getElementById(AtomicString("button1"));
  auto* button_ax_object = ax_object_cache->Get(button_element);
  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kSetAccessibilityFocus;
  button_ax_object->PerformAction(action_data);

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 2u);

  const auto& button = *root.children_nodes[0];
  const auto& div2 = *root.children_nodes[1];
  const auto& page_interaction_info = Content()->page_interaction_info;
  EXPECT_EQ(page_interaction_info->accessibility_focused_dom_node_id,
            button.content_attributes->dom_node_id);
  CheckGeometry(button, gfx::Rect(-20, -10, 30, 40), gfx::Rect(0, 0, 10, 30));
  EXPECT_FALSE(div2.content_attributes->geometry);

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  EXPECT_EQ(frame_interaction_info->accessibility_focused_dom_node_id,
            button.content_attributes->dom_node_id);
}

TEST_F(AIPageContentAgentTest, MousePosition) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    div {"
      "      position: absolute;"
      "      top: 100px;"
      "      left: 200px;"
      "    }"
      "  </style>"
      "  <div>text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Move the mouse to the middle of the page.
  FireMouseMoveEvent(gfx::PointF(150, 50));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& text = *root.children_nodes[0];
  CheckTextNode(text, "text");

  EXPECT_EQ(Content()->page_interaction_info->mouse_position->x(), 150);
  EXPECT_EQ(Content()->page_interaction_info->mouse_position->y(), 50);
}

TEST_F(AIPageContentAgentTest, MetaTags) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head>"
      "  <meta charset='UTF-8'>"
      "  <meta content='ignored'>"
      "  <meta name='author' content='George'>"
      "  <meta name='keywords' content='HTML, CSS, JavaScript'>"
      "  <meta name='nocontent'>"
      "  <meta name='emptycontent' content=''>"
      "  <meta id='nullcontent' name='nullcontent'>"
      "</head>"
      "<body>"
      "  <meta name='ignored'>"
      "  <iframe srcdoc=\""
      "    <head>"
      "      <meta charset='UTF-8'>"
      "      <meta name='author' content='Gary'>"
      "      <meta name='keywords' content='HTML, CSS, JavaScript'>"
      "    </head>"
      "    <body>child frame</body>"
      "  \""
      "  </iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Explicitly set the content of the nullcontent meta tag to the null atom to
  // test this case.
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementById(AtomicString("nullcontent"))
      ->setAttribute(html_names::kContentAttr, g_null_atom);

  auto options = mojom::blink::AIPageContentOptions::New();
  options->max_meta_elements = 32;
  GetAIPageContent(std::move(options));

  EXPECT_EQ(Content()->frame_data->meta_data.size(), 5u);

  EXPECT_EQ(Content()->frame_data->meta_data[0]->name, "author");
  EXPECT_EQ(Content()->frame_data->meta_data[0]->content, "George");

  EXPECT_EQ(Content()->frame_data->meta_data[1]->name, "keywords");
  EXPECT_EQ(Content()->frame_data->meta_data[1]->content,
            "HTML, CSS, JavaScript");

  EXPECT_EQ(Content()->frame_data->meta_data[2]->name, "nocontent");
  EXPECT_EQ(Content()->frame_data->meta_data[3]->content, "");

  EXPECT_EQ(Content()->frame_data->meta_data[3]->name, "emptycontent");
  EXPECT_EQ(Content()->frame_data->meta_data[3]->content, "");

  EXPECT_EQ(Content()->frame_data->meta_data[4]->name, "nullcontent");
  EXPECT_EQ(Content()->frame_data->meta_data[4]->content, "");

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& iframe = *root.children_nodes[0];
  EXPECT_EQ(iframe.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);

  const auto& iframe_data = *iframe.content_attributes->iframe_data;

  EXPECT_TRUE(iframe.content_attributes->iframe_data->content);
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data.size(), 2u);
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[0]->name,
            "author");
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[0]->content,
            "Gary");

  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[1]->name,
            "keywords");
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[1]->content,
            "HTML, CSS, JavaScript");
}

TEST_F(AIPageContentAgentTest, NestedIframesMetaTags) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head><meta name=author content=George></head>"
      "<body>parent"
      "  <iframe srcdoc=\""
      "    <head><meta name=author content=Gary></head>"
      "    <body>child"
      "      <iframe srcdoc='"
      "        <head><meta name=author content=Jordan></head>"
      "        <body>grandchild</body"
      "      '></iframe>"
      "    </body>"
      "  \"></iframe>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto options = mojom::blink::AIPageContentOptions::New();
  options->max_meta_elements = 32;
  GetAIPageContent(std::move(options));

  EXPECT_EQ(Content()->frame_data->meta_data.size(), 1u);

  EXPECT_EQ(Content()->frame_data->meta_data[0]->name, "author");
  EXPECT_EQ(Content()->frame_data->meta_data[0]->content, "George");

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 2u);

  const auto& iframe = *root.children_nodes[1];
  EXPECT_EQ(iframe.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);

  const auto& iframe_data = *iframe.content_attributes->iframe_data;
  EXPECT_TRUE(iframe_data.content);
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data.size(), 1u);

  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[0]->name,
            "author");
  EXPECT_EQ(iframe_data.content->get_local_frame_data()->meta_data[0]->content,
            "Gary");

  EXPECT_EQ(iframe.children_nodes.size(), 1u);

  // In the iframe children_nodes there is a root node that has two children.
  // The first child is a text node and the second is the subiframe. The key
  // thing we want to check here is that the subiframe has the correct metadata.
  const auto& subiframe = *iframe.children_nodes[0]->children_nodes[1];
  EXPECT_EQ(subiframe.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);

  const auto& subiframe_data = *subiframe.content_attributes->iframe_data;
  EXPECT_TRUE(subiframe_data.content);
  EXPECT_EQ(subiframe_data.content->get_local_frame_data()->meta_data.size(),
            1u);

  EXPECT_EQ(subiframe_data.content->get_local_frame_data()->meta_data[0]->name,
            "author");
  EXPECT_EQ(
      subiframe_data.content->get_local_frame_data()->meta_data[0]->content,
      "Jordan");
}

TEST_F(AIPageContentAgentTest, NodeIdAllowlist_DefaultModeTypePolicy) {
  // This page has a paragraph with a text child. It gives us a simple shape to
  // verify that type-based node-id policy does not implicitly propagate ids to
  // descendants.
  LoadNodeIdPolicyParagraphFixture();

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      {mojom::blink::AIPageContentAttributeType::kParagraph}));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& paragraph = *root.children_nodes[0];
  EXPECT_EQ(paragraph.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kParagraph);
  ASSERT_TRUE(paragraph.content_attributes->dom_node_id.has_value());
  EXPECT_GT(*paragraph.content_attributes->dom_node_id, kInvalidDOMNodeId);

  ASSERT_EQ(paragraph.children_nodes.size(), 1u);
  const auto& text = *paragraph.children_nodes[0];
  EXPECT_EQ(text.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);
  EXPECT_FALSE(text.content_attributes->dom_node_id.has_value());
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_UnsetOptionsPreserveLegacyIdEmission) {
  // If `node_id_allowlist` is unset, APC should preserve legacy broad emission.
  LoadNodeIdPolicyParagraphFixture();

  GetAIPageContent(GetAIPageContentOptionsForTest());

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& paragraph = *root.children_nodes[0];
  ASSERT_TRUE(paragraph.content_attributes->dom_node_id.has_value());

  ASSERT_EQ(paragraph.children_nodes.size(), 1u);
  const auto& text = *paragraph.children_nodes[0];
  ASSERT_TRUE(text.content_attributes->dom_node_id.has_value());
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_EmptyOptionsSuppressTypeBasedIds) {
  // With explicit but empty options, regular structural nodes should not emit
  // ids. The APC root still needs one so later metadata can point back to it.
  LoadNodeIdPolicyParagraphFixture();

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest());

  const auto& root = ContentRootNode();
  ASSERT_TRUE(root.content_attributes);
  ASSERT_TRUE(root.content_attributes->dom_node_id.has_value());
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& paragraph = *root.children_nodes[0];
  EXPECT_FALSE(paragraph.content_attributes->dom_node_id.has_value());

  ASSERT_EQ(paragraph.children_nodes.size(), 1u);
  const auto& text = *paragraph.children_nodes[0];
  EXPECT_FALSE(text.content_attributes->dom_node_id.has_value());
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_EmptyOptionsDoNotGenerateIdForSuppressedTextNode) {
  // Build a simple paragraph dynamically and verify APC does not generate a
  // DOM id for its text node when empty node-id options suppress output ids.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  ASSERT_TRUE(document->body());

  auto* paragraph = document->CreateRawElement(html_names::kPTag);
  paragraph->setAttribute(html_names::kIdAttr, AtomicString("dynamic_p"));
  auto* text_node = document->createTextNode("dynamic paragraph text");
  paragraph->appendChild(text_node);
  document->body()->appendChild(paragraph);

  // Precondition: this test is only meaningful if APC starts from an idless
  // text node.
  ASSERT_EQ(DOMNodeIds::ExistingIdForNode(text_node), kInvalidDOMNodeId);

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest());

  // The text node is suppressed by policy, so APC must not generate its id.
  EXPECT_EQ(DOMNodeIds::ExistingIdForNode(text_node), kInvalidDOMNodeId);

  // Keep the output-side assertion as an additional behavior guard.
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& output_paragraph = *root.children_nodes[0];
  ASSERT_EQ(output_paragraph.children_nodes.size(), 1u);
  const auto& output_text = *output_paragraph.children_nodes[0];
  EXPECT_FALSE(output_text.content_attributes->dom_node_id.has_value());
}

TEST_F(
    AIPageContentAgentTest,
    NodeIdAllowlist_AllowlistedParentDoesNotGenerateIdForSuppressedTextNode) {
  // The parent paragraph is allowlisted and may emit its id. The text child is
  // still suppressed and must remain idless before and after APC extraction.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  ASSERT_TRUE(document->body());

  auto* paragraph = document->CreateRawElement(html_names::kPTag);
  paragraph->setTextContent("allowlisted parent text");
  auto* text_node = paragraph->firstChild();
  ASSERT_TRUE(text_node);

  document->body()->appendChild(paragraph);
  ASSERT_EQ(DOMNodeIds::ExistingIdForNode(text_node), kInvalidDOMNodeId);

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      {mojom::blink::AIPageContentAttributeType::kParagraph}));

  EXPECT_EQ(DOMNodeIds::ExistingIdForNode(text_node), kInvalidDOMNodeId);

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& output_paragraph = *root.children_nodes[0];
  ASSERT_TRUE(output_paragraph.content_attributes->dom_node_id.has_value());
  ASSERT_EQ(output_paragraph.children_nodes.size(), 1u);
  const auto& output_text = *output_paragraph.children_nodes[0];
  EXPECT_FALSE(output_text.content_attributes->dom_node_id.has_value());
}

TEST_F(AIPageContentAgentTest, NodeIdAllowlist_ActionableNodesAlwaysShowId) {
  // Action execution depends on ids for actionable targets. This override
  // should apply even if the type allowlist is empty.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button id='button'>button</button>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& button = *root.children_nodes[0];
  ASSERT_TRUE(button.content_attributes->node_interaction_info);
  ASSERT_TRUE(button.content_attributes->dom_node_id.has_value());
  EXPECT_GT(*button.content_attributes->dom_node_id, kInvalidDOMNodeId);
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_AnchoredOffscreenActionableNodeLosesActionableState) {
  // A fixed popup item parked below the viewport is not reachable by
  // scrolling. It should therefore lose actionable metadata even if earlier
  // output-policy decisions already caused APC to mint a DOM id for it.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button id='trigger'>Open sizes</button>"
      "  <div id='sheet' style='position: fixed; left: 0; right: 0; bottom: 0;"
      "      transform: translateY(100%);'>"
      "    <button id='item'>Size 6.5</button>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto* trigger_node = FindNodeBySelector("#trigger");
  ASSERT_TRUE(trigger_node);
  ASSERT_TRUE(trigger_node->content_attributes->node_interaction_info);
  ASSERT_TRUE(trigger_node->content_attributes->dom_node_id.has_value());

  const auto* item_node =
      FindFormControlNodeWithTextSubstring(ContentRootNode(), "Size 6.5");
  ASSERT_TRUE(item_node);
  ASSERT_TRUE(item_node->content_attributes->node_interaction_info);
  EXPECT_TRUE(item_node->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(
      item_node->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(item_node->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      item_node->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTest, NodeIdAllowlist_FocusedNodeAlwaysShowsId) {
  // Focus metadata is consumed browser-side. The focused node must remain
  // id-backed even with an empty allowlist.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <input id='focused_input' value='x'>"
      "  <p id='paragraph'>visible paragraph text</p>"
      "  <script>"
      "    document.getElementById('focused_input').focus();"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest());

  const auto& page_interaction_info = Content()->page_interaction_info;
  ASSERT_TRUE(page_interaction_info->focused_dom_node_id.has_value());
  EXPECT_GT(*page_interaction_info->focused_dom_node_id, kInvalidDOMNodeId);

  const mojom::blink::AIPageContentNode* focused_node =
      FindNodeByDomNodeId(*page_interaction_info->focused_dom_node_id);
  ASSERT_TRUE(focused_node);
  ASSERT_TRUE(focused_node->content_attributes->dom_node_id.has_value());
  EXPECT_EQ(*focused_node->content_attributes->dom_node_id,
            *page_interaction_info->focused_dom_node_id);

  // Non-focused nodes should continue to suppress ids under empty allowlist
  // policy.
  ExpectSelectorNotInApcOutput("#paragraph");
}

TEST_F(AIPageContentAgentTest, NodeIdAllowlist_LabelForTargetAlwaysShowsId) {
  // `label_for_dom_node_id` is a metadata edge. The referenced control must
  // still emit a node id so browser-side linking remains valid.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <label for='name_input' id='name_label'>Name</label>"
      "  <input id='name_input' value='Ada'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto* label_node = FindNodeBySelector("#name_label");
  ASSERT_TRUE(label_node);
  ASSERT_TRUE(
      label_node->content_attributes->label_for_dom_node_id.has_value());

  const DOMNodeId target_dom_node_id =
      *label_node->content_attributes->label_for_dom_node_id;
  const auto* target_node = FindNodeByDomNodeId(target_dom_node_id);
  ASSERT_TRUE(target_node);
  ASSERT_TRUE(target_node->content_attributes->dom_node_id.has_value());
  EXPECT_EQ(*target_node->content_attributes->dom_node_id, target_dom_node_id);
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_LabelTargetShowsIdWhenLabelFollowsControl) {
  // The label can appear after its target control in layout order.
  // The target must still remain id-backed for label metadata round-trips.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <input id='name_input' value='Ada'>"
      "  <label for='name_input' id='name_label'>Name</label>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto* label_node = FindNodeBySelector("#name_label");
  ASSERT_TRUE(label_node);
  ASSERT_TRUE(
      label_node->content_attributes->label_for_dom_node_id.has_value());

  const DOMNodeId target_dom_node_id =
      *label_node->content_attributes->label_for_dom_node_id;
  const auto* target_node = FindNodeByDomNodeId(target_dom_node_id);
  ASSERT_TRUE(target_node);
  ASSERT_TRUE(target_node->content_attributes->dom_node_id.has_value());
  EXPECT_EQ(*target_node->content_attributes->dom_node_id, target_dom_node_id);
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_AccessibilityFocusedNodeAlwaysShowsId) {
  // Accessibility focus should force id emission even when type policy would
  // otherwise suppress ids.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button id='button1'>button1</button>"
      "  <div id='div2'>div2</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  ui::AXMode ax_mode = ui::kAXModeComplete;
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  auto context = std::make_unique<AXContext>(*document, ax_mode);
  auto* ax_object_cache =
      To<AXObjectCacheImpl>(document->ExistingAXObjectCache());
  ASSERT_TRUE(ax_object_cache);
  ax_object_cache->UpdateAXForAllDocuments();
  auto* button_element = document->getElementById(AtomicString("button1"));
  ASSERT_TRUE(button_element);
  auto* button_ax_object = ax_object_cache->Get(button_element);
  ASSERT_TRUE(button_ax_object);
  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kSetAccessibilityFocus;
  button_ax_object->PerformAction(action_data);

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest());

  const auto& page_interaction_info = Content()->page_interaction_info;
  ASSERT_TRUE(
      page_interaction_info->accessibility_focused_dom_node_id.has_value());
  EXPECT_GT(*page_interaction_info->accessibility_focused_dom_node_id,
            kInvalidDOMNodeId);

  const mojom::blink::AIPageContentNode* focused_node = FindNodeByDomNodeId(
      *page_interaction_info->accessibility_focused_dom_node_id);
  ASSERT_TRUE(focused_node);
  ASSERT_TRUE(focused_node->content_attributes->dom_node_id.has_value());

  // Non-focused nodes should continue to suppress ids under empty allowlist
  // policy.
  ExpectSelectorNotInApcOutput("#div2");
}

TEST_F(AIPageContentAgentTest, NodeIdAllowlist_SelectionNodesAlwaysShowId) {
  // Selection metadata references start/end DOM nodes and must remain
  // round-trippable even when the policy allowlist is empty.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='p1'>Paragraph 1</p>"
      "  <p id='p2'>Paragraph 2</p>"
      "  <p id='p3'>Paragraph 3</p>"
      "  <script>"
      "    const p1 = document.getElementById('p1');"
      "    const p2 = document.getElementById('p2');"
      "    const range = new Range();"
      "    range.setStart(p1.childNodes[0], 10);"
      "    range.setEnd(p2.childNodes[0], 9);"
      "    const selection = window.getSelection();"
      "    selection.removeAllRanges();"
      "    selection.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest());

  const auto& frame_interaction_info =
      Content()->frame_data->frame_interaction_info;
  ASSERT_TRUE(frame_interaction_info->selection);
  const auto& selection = *frame_interaction_info->selection;

  EXPECT_GT(selection.start_dom_node_id, kInvalidDOMNodeId);
  EXPECT_GT(selection.end_dom_node_id, kInvalidDOMNodeId);

  const auto* start_node = FindNodeByDomNodeId(selection.start_dom_node_id);
  ASSERT_TRUE(start_node);
  ASSERT_TRUE(start_node->content_attributes->dom_node_id.has_value());

  const auto* end_node = FindNodeByDomNodeId(selection.end_dom_node_id);
  ASSERT_TRUE(end_node);
  ASSERT_TRUE(end_node->content_attributes->dom_node_id.has_value());

  // Nodes unrelated to the selection should continue to suppress ids.
  ExpectSelectorNotInApcOutput("#p3");
}

TEST_F(AIPageContentAgentTest,
       NodeIdAllowlist_DefaultModeMultipleAllowlistedTypes) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <h1 id='heading'>Visible heading text</h1>"
      "  <p id='paragraph'>Visible paragraph text</p>"
      "  <div id='container'>Visible container text</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      {mojom::blink::AIPageContentAttributeType::kParagraph,
       mojom::blink::AIPageContentAttributeType::kHeading}));

  const auto* heading_node = FindNodeBySelector("#heading");
  ASSERT_TRUE(heading_node);
  ASSERT_TRUE(heading_node->content_attributes->dom_node_id.has_value());
  EXPECT_GT(*heading_node->content_attributes->dom_node_id, kInvalidDOMNodeId);

  const auto* paragraph_node = FindNodeBySelector("#paragraph");
  ASSERT_TRUE(paragraph_node);
  ASSERT_TRUE(paragraph_node->content_attributes->dom_node_id.has_value());
  EXPECT_GT(*paragraph_node->content_attributes->dom_node_id,
            kInvalidDOMNodeId);

  ExpectSelectorNotInApcOutput("#container");
}

TEST_F(AIPageContentAgentTest, Title) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head>"
      "  <title>test title</title>"
      "</head>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  EXPECT_EQ(Content()->frame_data->title, "test title");
}

bool ContainsRole(const Vector<mojom::blink::AIPageContentAnnotatedRole>& roles,
                  mojom::blink::AIPageContentAnnotatedRole role) {
  for (const auto& r : roles) {
    if (r == role) {
      return true;
    }
  }
  return false;
}

TEST_F(AIPageContentAgentTest, PaidContent) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
  <head>
  <script></script>
  <script type='unrelated'></script>
  <script type="application/ld+json">{this: "will fail parsing",}</script>
  <script type="application/ld+json">"not": "an object"</script>
  <script type="application/ld+json">{
    "@context": "http://schema.org",
    "@type": "NewsArticle",
    "mainEntityOfPage": "https://www.evergreengazette.com/world/world-news/",
    "headline": "City Council Debates Future of Automated Transit System",
    "alternativeHeadline": "City Council Debates Future of Automated Transit System",
    "dateModified": "2025-03-25T19:17:05.541Z",
    "datePublished": "2025-03-25T09:02:58.131Z",
    "description": "The City Council has been asked to discuss the future of automated transit systems, including the feasibility of a bus-on-rails system, in a special meeting on Thursday, March 28.",
    "author": [
        {
            "@type": "Person",
            "name": "Finlay Joy",
            "url": "https://www.evergreengazette.com/people/finlay-joy/"
        },
        {
            "@type": "Person",
            "name": "Calum Gerhard",
            "url": "https://www.evergreengazette.com/people/calum-gerhard/"
        }
    ],
    "isPartOf": {
        "@type": [
            "CreativeWork",
            "Product"
        ],
        "name": "The Evergreen Gazette",
        "productID": "evergreengazette.com:basic",
        "description": "The Evergreen Gazette is your trusted source for comprehensive local news, insightful analysis, and community-focused reporting.",
        "sku": "https://subscribe.evergreengazette.com",
        "image": "https://www.evergreengazette.com/evergreen-gazette-logo.png",
        "brand": {
            "@type": "brand",
            "name": "The Evergreen Gazette"
        },
        "offers": {
            "@type": "offer",
            "url": "https://subscribe.evergreengazette.com/acquisition?promo=h97"
        }
    },
    "publisher": {
        "@id": "evergreengazette.com",
        "@type": "NewsMediaOrganization",
        "name": "The Evergreen Gazette"
    },
    "isAccessibleForFree": false,
    "hasPart": {
        "@type": "WebPageElement",
        "cssSelector": ".paidContent",
        "isAccessibleForFree": false
    }
  }</script>
  <body>
    Content
    <div class="paidContent">Paid Content</div>
  </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node contains paid content.
  EXPECT_TRUE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  // The text node should not have the paid content role.
  const auto& text_node = *root.children_nodes[0];
  EXPECT_FALSE(
      ContainsRole(text_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  // The paid content node should have the paid content role.
  const auto& paid_node = *root.children_nodes[1];
  EXPECT_TRUE(
      ContainsRole(paid_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentContextMismatch) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "http://acme.org",
        "@type": "NewsArticle",
        "isAccessibleForFree": false,
        "hasPart": {
            "@type": "WebPageElement",
            "cssSelector": ".paidContent",
            "isAccessibleForFree": false
        }
      }</script>
      <body>
        Content
        <div class="paidContent">Paid Content</div>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node does not contain paid content.
  EXPECT_FALSE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  // The text node should not have the paid content role.
  const auto& text_node = *root.children_nodes[0];
  EXPECT_FALSE(
      ContainsRole(text_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  // The paid content node should have the paid content role.
  const auto& paid_node = *root.children_nodes[1];
  EXPECT_FALSE(
      ContainsRole(paid_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentRootOnly) {
  // Note that isAccessibleForFree = "False" to match real world examples.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "http://schema.org",
        "@type": "NewsArticle",
        "isAccessibleForFree": "False",
        "hasPart": {
          "@type": "unrelated"
        }
      }</script>
      <body>
        Content
        <div class="paidContent">Paid Content</div>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node contains paid content.
  EXPECT_TRUE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  // The text node should not have the paid content role.
  const auto& text_node = *root.children_nodes[0];
  EXPECT_FALSE(
      ContainsRole(text_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  // The paid content node should have the paid content role.
  const auto& paid_node = *root.children_nodes[1];
  EXPECT_FALSE(
      ContainsRole(paid_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentMicrodata) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "http://schema.org",
        "@type": "NewsArticle",
        "isAccessibleForFree": false
      }</script>
      <body>
        Content
        <div class="paidContent">
          <meta itemprop="isAccessibleForFree" content="false">
          Paid Content
        </div>
        <div class="paidContent">
          <meta itemprop="unrelated">
          Content
        </div>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node contains paid content.
  EXPECT_TRUE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  // The text node should not have the paid content role.
  const auto& text_node = *root.children_nodes[0];
  EXPECT_FALSE(
      ContainsRole(text_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  // The paid content node should have the paid content role.
  const auto& paid_node = *root.children_nodes[1];
  EXPECT_TRUE(
      ContainsRole(paid_node.content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentSomeYesSomeNo) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "http://schema.org",
        "@type": "NewsArticle",
        "isAccessibleForFree": false,
        "hasPart": {
            "@type": "WebPageElement",
            "cssSelector": ".paidContent",
            "isAccessibleForFree": false
        }
      }</script>
      <body>
        Content
        <div class="paidContent">Paid Content</div>
        <div>Free Content</div>
        <div class="paidContent">Paid Content</div>
        <div>Free Content</div>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node contains paid content.
  EXPECT_TRUE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  auto& nodes = root.children_nodes;

  // Every other node should have the paid content role.
  EXPECT_FALSE(
      ContainsRole(nodes[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(nodes[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_FALSE(
      ContainsRole(nodes[2]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(nodes[3]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_FALSE(
      ContainsRole(nodes[4]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentMultipleHasParts) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "https://schema.org",
        "@type": "NewsArticle",
        "mainEntityOfPage": {
          "@type": "WebPage",
          "@id": "https://example.org/article"
          },
        "isAccessibleForFree": false,
        "hasPart": [
          {
            "@type": "WebPageElement",
            "isAccessibleForFree": false,
            "cssSelector": ".section1"
          }, {
            "@type": "WebPageElement",
            "isAccessibleForFree": false,
            "cssSelector": ".section2"
          }
        ]
      }</script>
      <body>
        Content
        <div class="section1">Paid Content</div>
        <div class="section2">Paid Content</div>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node contains paid content.
  EXPECT_TRUE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();

  auto& nodes = root.children_nodes;
  EXPECT_FALSE(
      ContainsRole(nodes[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(nodes[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(nodes[2]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentSubframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <body>
      Parent doc is free!
      <iframe srcdoc='
        <script type="application/ld+json">{
          "@context": "http://schema.org",
          "@type": "NewsArticle",
          "isAccessibleForFree": false,
          "hasPart": {
              "@type": "WebPageElement",
              "cssSelector": ".paidContent",
              "isAccessibleForFree": false
          }
        }</script>
        <body>
          Content
          <div class="paidContent">Paid Content</div>
        </body>
      '></iframe>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node does not contain paid content.
  EXPECT_FALSE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();
  auto& nodes = root.children_nodes;

  EXPECT_FALSE(
      ContainsRole(nodes[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  const auto& iframe = nodes[1];
  EXPECT_EQ(iframe->content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_TRUE(iframe->content_attributes->iframe_data->content);
  EXPECT_TRUE(
      iframe->content_attributes->iframe_data->content->get_local_frame_data()
          ->contains_paid_content);

  auto& children = iframe->children_nodes[0]->children_nodes;
  EXPECT_FALSE(
      ContainsRole(children[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(children[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, PaidContentSubframeMicrodata) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <script type="application/ld+json">{
        "@context": "https://schema.org",
        "@type": "NewsArticle",
        "isAccessibleForFree": true
      }</script>
      <body>
        Free Content
        <div class="paidContent">
          <meta itemprop="isAccessibleForFree" content="false">
          Microdata not checked
        </div>
        <iframe srcdoc='
          <script type="application/ld+json">{
            "@context": "http://schema.org",
            "@type": "NewsArticle",
            "isAccessibleForFree": false
          }</script>
          <body>
            Content
            <div class="paidContent">
              <meta itemprop="isAccessibleForFree" content="false">
              Paid Content
            </div>
          </body>
        '></iframe>
        <iframe srcdoc='
          <body>
            Content
            <div class="paidContent">
              <meta itemprop="isAccessibleForFree" content="false">
              Microdata not checked
            </div>
          </body>
        '></iframe>
        <iframe srcdoc='
          <script type="application/ld+json">{
            "@context": "http://schema.org",
            "@type": "NewsArticle",
            "isAccessibleForFree": false
          }</script>
          <body>
            Content
            <div class="paidContent">
              <meta itemprop="isAccessibleForFree" content="false">
              Paid Content
            </div>
          </body>
        '></iframe>
      </body>
  )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // The root node does not contain paid content.
  EXPECT_FALSE(Content()->frame_data->contains_paid_content);

  const auto& root = ContentRootNode();
  auto& nodes = root.children_nodes;

  EXPECT_FALSE(
      ContainsRole(nodes[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_FALSE(
      ContainsRole(nodes[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  const auto& iframe1 = nodes[2];
  EXPECT_EQ(iframe1->content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_TRUE(iframe1->content_attributes->iframe_data->content);
  EXPECT_TRUE(
      iframe1->content_attributes->iframe_data->content->get_local_frame_data()
          ->contains_paid_content);

  const auto& children1 = iframe1->children_nodes[0]->children_nodes;
  EXPECT_FALSE(
      ContainsRole(children1[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(children1[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  const auto& iframe2 = nodes[4];
  EXPECT_EQ(iframe2->content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_TRUE(iframe2->content_attributes->iframe_data->content);
  EXPECT_FALSE(
      iframe2->content_attributes->iframe_data->content->get_local_frame_data()
          ->contains_paid_content);

  const auto& children2 = iframe2->children_nodes[0]->children_nodes;
  EXPECT_FALSE(
      ContainsRole(children2[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_FALSE(
      ContainsRole(children2[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));

  const auto& iframe3 = nodes[6];
  EXPECT_EQ(iframe3->content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kIframe);
  EXPECT_TRUE(iframe3->content_attributes->iframe_data->content);
  EXPECT_TRUE(
      iframe3->content_attributes->iframe_data->content->get_local_frame_data()
          ->contains_paid_content);

  const auto& children3 = iframe3->children_nodes[0]->children_nodes;
  EXPECT_FALSE(
      ContainsRole(children3[0]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
  EXPECT_TRUE(
      ContainsRole(children3[1]->content_attributes->annotated_roles,
                   mojom::blink::AIPageContentAnnotatedRole::kPaidContent));
}

TEST_F(AIPageContentAgentTest, AnchorInInlineWithFloatingSibling) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<!DOCTYPE html>"
      "<body style='margin:0; font: 1px/1px Ahem'>"
      "  <span>"
      "  <a href='https://www.google.com'>"
      "    <div style='position: relative; float: left;'>text in div</div>"
      "    <span>text</span>"
      "  </a>"
      "  </span>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  const mojom::blink::AIPageContentNode* anchor = FindNodeBySelector("a");
  ASSERT_TRUE(anchor->content_attributes->geometry);
  CheckAnchorNode(*anchor, blink::KURL("https://www.google.com/"), {});
  ASSERT_TRUE(anchor->content_attributes->node_interaction_info);
  EXPECT_TRUE(anchor->content_attributes->node_interaction_info
                  ->document_scoped_z_order);
  CheckGeometry(*anchor, gfx::Rect(11, 0, 4, 1), gfx::Rect(11, 0, 4, 1));
}

TEST_F(AIPageContentAgentTest, OverflowHiddenGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div style='width: 100px; height: 100px; overflow-y: hidden;'>"
      "     <article style='width: 50px; height: 300px;'></article>"
      "   </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& outer = ContentRootNode().children_nodes[0];
  const auto& article = outer->children_nodes[0];
  CheckAnnotatedRole(*article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);

  EXPECT_GT(*article->content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *outer->content_attributes->node_interaction_info
                 ->document_scoped_z_order);

  CheckGeometry(*outer, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
  CheckGeometry(*article, gfx::Rect(8, 8, 50, 300), gfx::Rect(8, 8, 50, 100));
}

TEST_F(AIPageContentAgentTest, OverflowVisibleGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; overflow-y: visible;'>"
      "    <article style='width: 50px; height: 300px;'></article>"
      "  </section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& outer = ContentRootNode().children_nodes[0];
  const auto& article = outer->children_nodes[0];
  CheckAnnotatedRole(*article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);

  EXPECT_GT(*article->content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *outer->content_attributes->node_interaction_info
                 ->document_scoped_z_order);

  CheckGeometry(*outer, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
  CheckGeometry(*article, gfx::Rect(8, 8, 50, 300), gfx::Rect(8, 8, 50, 300));
}

TEST_F(AIPageContentAgentTest, BlurGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; filter: "
      "blur(10px);'></section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& section = ContentRootNode().children_nodes[0];
  CheckAnnotatedRole(*section,
                     mojom::blink::AIPageContentAnnotatedRole::kSection);

  // Although blurring causes the rectangle to show outside of the 100x100 rect,
  // the extra area is not hit testable, and is therefore not included in the
  // visible bounding box.
  CheckGeometry(*section, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
}

TEST_F(AIPageContentAgentTest, GeomtryAbsPos) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; position: absolute; top: "
      "200px; left: 200px;'>"
      "</section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& section = ContentRootNode().children_nodes[0];
  CheckAnnotatedRole(*section,
                     mojom::blink::AIPageContentAnnotatedRole::kSection);

  CheckGeometry(*section, gfx::Rect(200, 200, 100, 100),
                gfx::Rect(200, 200, 100, 100));
}

TEST_F(AIPageContentAgentTest, GeometryTransform) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; transform: "
      "translate(200px, 200px)'>"
      "</section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& section = ContentRootNode().children_nodes[0];
  CheckAnnotatedRole(*section,
                     mojom::blink::AIPageContentAnnotatedRole::kSection);

  CheckGeometry(*section, gfx::Rect(208, 208, 100, 100),
                gfx::Rect(208, 208, 100, 100));
}

TEST_F(AIPageContentAgentTest, CursorForClickability) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div style='cursor: pointer'>"
      "    <p>no-click</p>"
      "    <p style='cursor: pointer'>click</p>"
      "  </div>"
      "  <article>article</article>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(ContentRootNode().children_nodes.size(), 2u);

  const auto& cursor = *ContentRootNode().children_nodes[0];
  EXPECT_TRUE(cursor.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(cursor, {ClickabilityReason::kCursorPointer});

  const auto& no_click = *cursor.children_nodes[0];
  EXPECT_TRUE(no_click.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(no_click);

  const auto& click = *cursor.children_nodes[1];
  EXPECT_TRUE(click.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(click, {ClickabilityReason::kCursorPointer});

  const auto& article = *ContentRootNode().children_nodes[1];
  EXPECT_TRUE(article.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(article);
}

TEST_F(AIPageContentAgentTest, LinkForClickability) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <a href='test.com'>valid</a>"
      "  <a>invalid</a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(ContentRootNode().children_nodes.size(), 3u);

  const auto& valid = *ContentRootNode().children_nodes[0];
  EXPECT_TRUE(valid.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(valid, {ClickabilityReason::kCursorPointer});

  CheckTextNode(*ContentRootNode().children_nodes[1], " ");

  const auto& invalid = *ContentRootNode().children_nodes[2];
  EXPECT_TRUE(invalid.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(invalid);
}

TEST_F(AIPageContentAgentTest, LabelWithForSibling) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      " <input type='checkbox' id='myCheckbox' />"
      " <label for='myCheckbox'>Check me!</label>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 3u);

  const auto& input = *root.children_nodes[0];
  CheckFormControlNode(input, mojom::blink::FormControlType::kInputCheckbox);
  ASSERT_TRUE(input.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(input,
                                 {ClickabilityReason::kClickableControl});
  EXPECT_EQ(input.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);

  CheckTextNode(*root.children_nodes[1], " ");

  const auto& label = *root.children_nodes[2];
  CheckLabelNode(label);
  ASSERT_TRUE(label.content_attributes->node_interaction_info);
  EXPECT_TRUE(label.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_EQ(label.content_attributes->label_for_dom_node_id,
            input.content_attributes->dom_node_id);
}

TEST_F(AIPageContentAgentTest, LabelGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<style>body * { margin:0; padding:0; font:1px/1px 'Ahem'; }</style>"
      "<body style='margin: 3px;'>"
      " <label for='myCheckbox'>1234567890</label>"
      " <input type='checkbox' id='myCheckbox' "
      "        style='width:1px;height:1px;appearance:none;'/>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 3u);

  const auto& label = *root.children_nodes[0];
  CheckLabelNode(label);
  ASSERT_TRUE(label.content_attributes->node_interaction_info);
  EXPECT_TRUE(label.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());

  CheckTextNode(*root.children_nodes[1], " ");

  const auto& input = *root.children_nodes[2];
  CheckFormControlNode(input, mojom::blink::FormControlType::kInputCheckbox);
  ASSERT_TRUE(input.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(input,
                                 {ClickabilityReason::kClickableControl});
  EXPECT_EQ(input.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);

  EXPECT_EQ(label.content_attributes->label_for_dom_node_id,
            input.content_attributes->dom_node_id);

  ASSERT_TRUE(label.content_attributes->geometry);
  const auto& label_geometry = *label.content_attributes->geometry;
  // With the 1px Ahem font loaded above, each glyph occupies a 1x1 cell so the
  // 10-character label spans exactly 10x1 CSS pixels.
  EXPECT_EQ(label_geometry.outer_bounding_box, gfx::Rect(3, 3, 10, 1));
  EXPECT_EQ(label_geometry.visible_bounding_box,
            label_geometry.outer_bounding_box);
}

TEST_F(AIPageContentAgentTest, LabelWithForDescendant) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      " <label>"
      "   <input type='checkbox' id='myCheckbox' />"
      "Check me!"
      "</label>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& label = *root.children_nodes[0];
  EXPECT_EQ(label.children_nodes.size(), 2u);
  CheckLabelNode(label);
  ASSERT_TRUE(label.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(label);

  const auto& input = *label.children_nodes[0];
  CheckFormControlNode(input, mojom::blink::FormControlType::kInputCheckbox);
  ASSERT_TRUE(input.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(input,
                                 {ClickabilityReason::kClickableControl});
  EXPECT_EQ(label.content_attributes->label_for_dom_node_id,
            input.content_attributes->dom_node_id);

  CheckTextNode(*label.children_nodes[1], "Check me!");
}

TEST_F(AIPageContentAgentTest, SVGWithText) {
  ScopedAIPageContentIncludeSVGSubtreeForTest scoped_feature(
      /*enabled=*/true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <svg width='400' height='200'>"
      "    <text x='50%' y='50/%' font-size='24'>"
      "      Hello SVG Text!"
      "    </text>"
      "  </svg>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& svg = *ContentRootNode().children_nodes[0];
  EXPECT_EQ(svg.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kSvgRoot);
  ASSERT_TRUE(svg.content_attributes->svg_root_data);
  EXPECT_EQ(svg.content_attributes->svg_root_data->inner_text,
            "Hello SVG Text!");

  const auto& text_child = *svg.children_nodes[0];
  EXPECT_EQ(text_child.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);
  CheckTextNode(text_child, "Hello SVG Text!");
}

TEST_F(AIPageContentAgentTest, SVGWithNoText) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <svg width='400' height='200' style='content-visibility: hidden'>"
      "    <text x='50%' y='50/%' font-size='24'>"
      "      Hello SVG Text!"
      "    </text>"
      "  </svg>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& svg = *ContentRootNode().children_nodes[0];
  EXPECT_EQ(svg.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kSvgRoot);
  ASSERT_TRUE(svg.content_attributes->svg_root_data);
  EXPECT_FALSE(svg.content_attributes->svg_root_data->inner_text);

  // Only visible text nodes are extracted.
  EXPECT_EQ(svg.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest, SVGSubtreeContainersAreKept) {
  ScopedAIPageContentIncludeSVGSubtreeForTest scoped_feature(
      /*enabled=*/true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <svg width='400' height='200'>"
      "    <a href='example.html'>"
      "      <image/>"
      "      <rect width='10%' height='10%' fill='red'/>"
      "      <text x='50%' y='50/%' font-size='24'>"
      "        Hello SVG Text!"
      "      </text>"
      "    </a>"
      "  </svg>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementsByTagName(AtomicString("image"))
      ->item(0)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

  GetAIPageContentWithActionableElements();

  const auto& svg = *ContentRootNode().children_nodes[0];
  EXPECT_EQ(svg.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kSvgRoot);
  ASSERT_TRUE(svg.content_attributes->svg_root_data);
  EXPECT_EQ(svg.content_attributes->svg_root_data->inner_text,
            "Hello SVG Text!");

  ASSERT_EQ(svg.children_nodes.size(), 1u);
  const auto& a_child = *svg.children_nodes[0];
  EXPECT_EQ(a_child.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kContainer);
  ASSERT_TRUE(a_child.content_attributes->node_interaction_info);
  EXPECT_FALSE(a_child.content_attributes->node_interaction_info
                   ->clickability_reasons.empty());

  ASSERT_EQ(a_child.children_nodes.size(), 3u);

  const auto& image_child = *a_child.children_nodes[0];
  EXPECT_EQ(image_child.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kImage);

  // Non-text, non-image elements are processed as generic containers.
  const auto& rect_child = *a_child.children_nodes[1];
  EXPECT_EQ(rect_child.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kContainer);

  const auto& text_child = *a_child.children_nodes[2];
  EXPECT_EQ(text_child.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);
  CheckTextNode(text_child, "Hello SVG Text!");
  ASSERT_TRUE(text_child.content_attributes->node_interaction_info);
  EXPECT_TRUE(text_child.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTest, Canvas) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    canvas {"
      "      width: 200px;"
      "      height: 300px;"
      "    }"
      "  </style>"
      "  <canvas id='myCanvas' width='100' height='200'></canvas>"
      "  <script>"
      "    const canvas = document.getElementById('myCanvas');"
      "    const ctx = canvas.getContext('2d');"
      "    ctx.fillStyle = 'pink';"
      "    ctx.fillRect(0, 0, 100, 200);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& canvas = *ContentRootNode().children_nodes[0];
  EXPECT_EQ(canvas.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kCanvas);
  ASSERT_TRUE(canvas.content_attributes->canvas_data);
  EXPECT_EQ(canvas.content_attributes->canvas_data->layout_size,
            gfx::Size(200, 300));
}

TEST_F(AIPageContentAgentTest, AriaLabelledBy) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      " <div id='hiddenLabel1' style='display: none;'>and first</div>"
      " <div id='hiddenLabel2' style='display: none;'>and second</div>"
      " <input type='text' aria-labelledby='hiddenLabel1 hiddenLabel2' "
      "aria-label='on element'/>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  const auto& input = *root.children_nodes[0];
  CheckFormControlNode(input, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(input.content_attributes->label, "on element and first and second");
}

TEST_F(AIPageContentAgentTest, RedundantLabelRemovalDisabledByDefault) {
  EXPECT_FALSE(
      RuntimeEnabledFeatures::AIPageContentLabelRemoveRedundantEnabled());
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<button id='duplicate' aria-label='Open'>Open</button>"
      "<button id='fallback' title='Tooltip'>Other text</button>",
      url_test_helpers::ToKURL("http://foobar.com"));
  for (bool additional : {false, true}) {
    SCOPED_TRACE(additional);
    ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
        additional);
    for (bool whole_word : {false, true}) {
      SCOPED_TRACE(whole_word);
      ScopedAIPageContentLabelRemoveRedundantWholeWordMatchingForTest matching(
          whole_word);
      for (bool remove : {false, true}) {
        SCOPED_TRACE(remove);
        ScopedAIPageContentLabelRemoveRedundantForTest removal(remove);
        GetAIPageContentWithActionableElements();
        const auto* duplicate = FindNodeBySelector("#duplicate");
        ASSERT_TRUE(duplicate);
        EXPECT_EQ(duplicate->content_attributes->label, remove ? "" : "Open");
        const auto* fallback = FindNodeBySelector("#fallback");
        ASSERT_TRUE(fallback);
        EXPECT_EQ(fallback->content_attributes->label,
                  additional ? "Tooltip" : "");
      }
    }
  }
}

TEST_F(AIPageContentAgentTest, ImageFallbackLabelsDoNotRepeatCaptions) {
  ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(true);
  ScopedAIPageContentIncludeSVGSubtreeForTest include_svg_subtree(true);
  struct TestCase {
    const char* html;
    const char* caption;
    const char* label;
  };
  const TestCase cases[] = {
      // A missing alt uses title as the caption; an empty alt is decorative.
      {"<img id='target' src='IMAGE' title='Tooltip'>", "Tooltip", ""},
      {"<img id='target' src='IMAGE' alt='' title='Tooltip'>", "", ""},
      // A separate tooltip and ARIA text must still supply labels.
      {"<img id='target' src='IMAGE' alt='Caption' title='Tooltip'>", "Caption",
       "Tooltip"},
      {"<img id='target' src='IMAGE' title='Tooltip' aria-label='ARIA'>",
       "Tooltip", "ARIA"},
      // SVG title and description are already captured in image_caption.
      {"<svg><image id='target' width='20' height='20' href='IMAGE'>"
       "<title>Caption</title></image></svg>",
       "Caption", ""},
      {"<svg><image id='target' width='20' height='20' href='IMAGE'>"
       "<desc>Caption</desc></image></svg>",
       "Caption", ""},
      {"<svg><image id='target' width='20' height='20' href='IMAGE' "
       "aria-label='ARIA'><title>Caption</title></image></svg>",
       "Caption", "ARIA"},
  };
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.html);
    String html(test_case.html);
    html.Replace("IMAGE", kSmallImage);
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame(), html.Utf8(),
        url_test_helpers::ToKURL("http://foobar.com"));
    // Avoid producing duplicate fallbacks even when the removal pass is off.
    for (bool remove : {false, true}) {
      SCOPED_TRACE(remove);
      ScopedAIPageContentLabelRemoveRedundantForTest removal(remove);
      GetAIPageContentWithActionableElements();
      const auto* node = FindNodeBySelector("#target");
      ASSERT_TRUE(node);
      ASSERT_TRUE(node->content_attributes->image_info);
      EXPECT_EQ(node->content_attributes->image_info->image_caption,
                test_case.caption);
      EXPECT_EQ(node->content_attributes->label, test_case.label);
    }
  }
}

TEST_F(AIPageContentAgentTest, AdditionalLabelFallbacks) {
  class DefaultLabelsPlatform final : public TestingPlatformSupport {
   public:
    WebString QueryLocalizedString(int) override {
      return WebString("Default label");
    }
  };
  // Return nonempty default labels so the test detects them if they are used.
  // The test platform normally has no translations and returns empty strings.
  ScopedTestingPlatformSupport<DefaultLabelsPlatform> platform;
  ScopedAIPageContentIncludeSVGSubtreeForTest include_svg_subtree(true);
  struct TestCase {
    const char* html;
    const char* expected_label;
    const char* baseline_label = "";
    const char* svg_image_caption = nullptr;
  };
  const TestCase cases[] = {
      {"<button id='target' title='Open settings'></button>", "Open settings"},
      {"<button id='target' title='   '></button>", ""},
      // Keep surrounding spaces when a label contains text.
      {"<button id='target' title='  Open settings  '></button>",
       "  Open settings  "},
      // Skip whitespace-only labels and try the next source.
      {"<input id='target' type='image' src='IMAGE' alt='  ' value='Send' "
       "title='Tooltip'>",
       "Send"},
      {"<input id='target' type='image' src='IMAGE' alt='  ' value='  ' "
       "title='Tooltip'>",
       "Tooltip"},
      {"<table id='target' summary='  ' title='Tooltip'>"
       "<tr><td>2026</td></tr></table>",
       "Tooltip"},
      {"<img id='target' alt='Caption' title='Tooltip' "
       "style='content: url(IMAGE) / \"  \"'>",
       "Tooltip"},
      {"<svg><a id='target' xmlns:xlink='http://www.w3.org/1999/xlink' "
       "xlink:title='  ' href='/link'><title> </title><desc>Details</desc>"
       "<rect width='20' height='20'/></a></svg>",
       "Details"},
      {"<button id='target' title='Open'>Open</button>", ""},
      {"<button id='target' title='  Open  '>Open</button>", ""},
      // By default, remove a label only if it matches an entire text node.
      // Keep it if it matches only part of that text or is longer than it.
      {"<button id='target' title='Open'>Please Open settings</button>",
       "Open"},
      {"<button id='target' title='  Open  '>Please Open settings</button>",
       "  Open  "},
      {"<button id='target' title='sett'>Open settings</button>", "sett"},
      {"<button id='target' title='Open settings'>Open</button>",
       "Open settings"},
      {"<button id='target' aria-label='lock'>currently unlocked</button>",
       "lock", "lock"},
      {"<button id='target' title='Open'>open</button>", "Open"},
      {"<img id='target' src='IMAGE' alt='caption' title='Caption'>",
       "Caption"},
      // Match against individual extracted text nodes without joining them.
      {"<button id='target' aria-label='Open'><span>Open</span>"
       "<span> settings</span></button>",
       "", "Open"},
      {"<button id='target' aria-label='Open settings'><span>Open</span>"
       "<span> settings</span></button>",
       "Open settings", "Open settings"},
      // Text in an earlier sibling must not remove this element's label.
      {"<button>Open</button><button id='target' title='Open'>Close</button>",
       "Open"},
      {R"(<button id='target' aria-label='Open'>
            <iframe srcdoc="<span>Open</span>"></iframe></button>)",
       "Open", "Open"},
      {"<img id='target' alt='Caption' title='Tooltip' "
       "style='content: url(IMAGE) / \"\"'>",
       ""},
      // ARIA labels use exact matching by default. Keep them when the flag is
      // off. After removing a repeated label, do not try fallback label
      // sources.
      {"<button id='target' aria-label='Open'>Please Open settings</button>",
       "Open", "Open"},
      {"<button id='target' aria-label='Open' title='Tooltip'>Open</button>",
       "", "Open"},
      {"<button id='target' aria-label='  Open  '>Please Open "
       "settings</button>",
       "  Open  ", "  Open  "},
      {"<button id='target' aria-label='Open settings'>Open</button>",
       "Open settings", "Open settings"},
      {"<span id='name' hidden>Open</span>"
       "<button id='target' aria-labelledby='name'>Please Open "
       "settings</button>",
       "Open", "Open"},
      {"<span id='name' hidden>Open</span>"
       "<button id='target' aria-labeledby='name'>Please Open "
       "settings</button>",
       "Open", "Open"},
      {"<button id='target' aria-label='ARIA' title='Tooltip'></button>",
       "ARIA", "ARIA"},
      {"<span id='name' hidden>Reference</span>"
       "<button id='target' aria-labelledby='name' title='Tooltip'></button>",
       "Reference", "Reference"},
      {"<span id='name' hidden> </span>"
       "<button id='target' aria-label=' ' aria-labelledby='name' "
       "title='Tooltip'></button>",
       "Tooltip"},
      {"<button id='target' aria-labelledby='missing' "
       "title='Tooltip'></button>",
       "Tooltip"},
      // Accept the older aria-labeledby spelling too.
      // The standard spelling wins when both attributes are present.
      {"<span id='name' hidden>Reference</span>"
       "<button id='target' aria-labeledby='name' title='Tooltip'></button>",
       "Reference", "Reference"},
      {"<span id='name' hidden>Standard</span>"
       "<span id='legacy' hidden>Legacy</span>"
       "<button id='target' aria-labelledby='name' aria-labeledby='legacy' "
       "title='Tooltip'></button>",
       "Standard", "Standard"},
      {"<span id='legacy' hidden>Legacy</span>"
       "<button id='target' aria-labelledby='' aria-labeledby='legacy' "
       "title='Tooltip'></button>",
       "Tooltip"},
      {"<input id='target' type='image' src='IMAGE' alt='Search' "
       "title='Tooltip'>",
       "Search"},
      {"<input id='target' type='image' src='IMAGE' alt='' title='Search'>",
       "Search"},
      {"<input id='target' type='image' src='IMAGE' value='Send'>", "Send"},
      // Leave image buttons unlabeled when the page provides no label text.
      {"<input id='target' type='image' src='IMAGE'>", ""},
      {"<input id='target' type='image' src='IMAGE' alt=' ' value=' ' "
       "title=' '>",
       ""},
      {"<input id='target' type='image' src='IMAGE' aria-label='ARIA' "
       "alt='Alt'>",
       "ARIA", "ARIA"},
      {"<table id='target' summary='Annual sales' title='Tooltip'>"
       "<tr><td>2026</td></tr></table>",
       "Annual sales"},
      // Select the fallback label before checking for repeated text. If it
      // repeats that text, remove it without trying another label source.
      {"<table id='target' summary='Annual sales' title='Tooltip'>"
       "<tr><td>Annual sales</td></tr></table>",
       ""},
      {"<svg id='target'><title>Chart</title><text y='20'>Chart</text></svg>",
       ""},
      {"<svg id='target'><title>Chart</title><text y='20'>Sales "
       "Chart</text></svg>",
       "Chart"},
      {"<svg id='target'><title>Chart</title><text y='20'>Sales</text></svg>",
       "Chart"},
      {"<svg id='target'><title>Chart</title><desc>Annual sales</desc></svg>",
       "Chart"},
      {"<svg id='target'><title> </title><desc>Annual sales</desc></svg>",
       "Annual sales"},
      {"<svg id='target' aria-label='ARIA'><title>Chart</title></svg>", "ARIA",
       "ARIA"},
      {"<svg id='target'><g><title>Nested title</title></g></svg>", ""},
      {"<svg><a id='target' xmlns:xlink='http://www.w3.org/1999/xlink' "
       "xlink:title='SVG link' href='/link'><rect width='20' height='20'/>"
       "</a></svg>",
       "SVG link"},
      {"<svg><image id='target' width='20' height='20' href='IMAGE'>"
       "<title>SVG image</title></image></svg>",
       "", "", "SVG image"},
      {"<svg><image id='target' width='20' height='20' href='IMAGE' "
       "aria-label='ARIA'><desc>SVG description</desc></image></svg>",
       "ARIA", "ARIA", "SVG description"},
      {"<img id='target' style='content: url(IMAGE) / \"CSS alternative\"'>",
       "CSS alternative"},
      // Compare fallback and ARIA labels with the image caption. By default,
      // keep labels that differ from the caption or match only part of it.
      {"<img id='target' alt='Caption' "
       "style='content: url(IMAGE) / \"Caption\"'>",
       ""},
      {"<img id='target' alt='Caption' "
       "style='content: url(IMAGE) / \"Different text\"'>",
       "Different text"},
      {"<img id='target' src='IMAGE' alt='Caption' title='Caption'>", ""},
      {"<img id='target' src='IMAGE' alt='An Open settings icon' title='Open'>",
       "Open"},
      {"<img id='target' src='IMAGE' alt='An Open settings icon' title='  Open "
       " '>",
       "  Open  "},
      {"<img id='target' src='IMAGE' alt='Open' title='Open settings'>",
       "Open settings"},
      {"<img id='target' src='IMAGE' alt='An Open settings icon' "
       "aria-label='Open'>",
       "Open", "Open"},
      {"<span id='name' hidden>Open</span>"
       "<img id='target' src='IMAGE' alt='An Open settings icon' "
       "aria-labelledby='name'>",
       "Open", "Open"},
      {"<img id='target' src='IMAGE' alt='Caption' title='Different text'>",
       "Different text"},
      {"<img id='target' src='IMAGE' alt='Caption' aria-label='Caption'>", "",
       "Caption"},
      // This text already appears in image captions, form fields, or text
      // nodes.
      {"<img id='target' src='IMAGE' alt='Image caption'>", ""},
      {"<img id='target' src='IMAGE' title='Image caption'>", ""},
      {"<img id='target' src='IMAGE' alt='' title='Decorative image'>", ""},
      {"<input id='target' placeholder='Placeholder'>", ""},
      {"<input id='target' type='submit' value='Send'>", ""},
      {"<label for='target'>Name</label><input id='target'>", ""},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.html);
    String html(test_case.html);
    html.Replace("IMAGE", kSmallImage);
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame(), html.Utf8(),
        url_test_helpers::ToKURL("http://foobar.com"));
    const DOMNodeId target_id = GetDomNodeIdForSelector("#target");

    // Check new label sources with AIPageContentLabelExpandFallbackSources on
    // and off. The disabled flag must preserve existing behavior.
    for (bool enabled : {false, true}) {
      SCOPED_TRACE(enabled);
      auto options = GetAIPageContentOptionsForTest();
      options->mode = mojom::blink::AIPageContentMode::kActionableElements;
      ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
          enabled);
      ScopedAIPageContentLabelRemoveRedundantForTest removal(enabled);
      GetAIPageContent(std::move(options));
      const auto* node = FindNodeByDomNodeId(target_id);
      ASSERT_TRUE(node);
      EXPECT_EQ(node->content_attributes->label,
                String(enabled ? test_case.expected_label
                               : test_case.baseline_label));
      if (test_case.svg_image_caption) {
        ASSERT_TRUE(node->content_attributes->image_info);
        const String& caption =
            node->content_attributes->image_info->image_caption;
        if (enabled) {
          EXPECT_EQ(caption, test_case.svg_image_caption);
        } else {
          EXPECT_TRUE(caption.empty());
        }
      }
    }
  }
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AIPageContentAgentTest, PopupRedundantLabels) {
  base::test::ScopedFeatureList popup_feature;
  popup_feature.InitAndEnableFeature(
      blink::features::kAIPageContentIncludePopupWindows);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<select id='opener'><option>Option</option></select>"
      "<p>Main page text</p>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* opener =
      To<HTMLSelectElement>(document.getElementById(AtomicString("opener")));
  auto* menu = MakeGarbageCollected<InternalPopupMenu>(
      MakeGarbageCollected<EmptyChromeClient>(), *opener);
  auto* web_view = document.GetPage()->GetChromeClient().GetWebView();
  auto* popup = web_view->OpenPagePopup(menu);
  ASSERT_TRUE(popup);
  popup->DidShowPopup();
  auto& popup_document = *popup->GetDocument().Unwrap<Document>();
  popup_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<button id='duplicate' aria-label='Same'>Same</button>"
      "<button id='sibling' aria-label='Same'>Other text</button>"
      "<button id='main-text' aria-label='Main page text'>Popup text</button>");
  popup_document.View()->UpdateAllLifecyclePhasesForTest();
  const DOMNodeId duplicate_id =
      popup_document.getElementById(AtomicString("duplicate"))->GetDomNodeId();
  const DOMNodeId sibling_id =
      popup_document.getElementById(AtomicString("sibling"))->GetDomNodeId();
  const DOMNodeId main_text_id =
      popup_document.getElementById(AtomicString("main-text"))->GetDomNodeId();

  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
        enabled);
    ScopedAIPageContentLabelRemoveRedundantForTest removal(enabled);
    GetAIPageContentWithActionableElements();
    ASSERT_TRUE(Content()->frame_data->popup);
    const auto& popup_root = *Content()->frame_data->popup->root_node;
    const auto* duplicate = FindNodeByDomNodeId(popup_root, duplicate_id);
    ASSERT_TRUE(duplicate);
    EXPECT_EQ(duplicate->content_attributes->label, enabled ? "" : "Same");
    const auto* sibling = FindNodeByDomNodeId(popup_root, sibling_id);
    ASSERT_TRUE(sibling);
    EXPECT_EQ(sibling->content_attributes->label, "Same");
    const auto* main_text = FindNodeByDomNodeId(popup_root, main_text_id);
    ASSERT_TRUE(main_text);
    EXPECT_EQ(main_text->content_attributes->label, "Main page text");
  }
  popup->ClosePopup();
}
#endif

TEST_F(AIPageContentAgentTest, LabelWholeWordMatching) {
  ScopedAIPageContentLabelRemoveRedundantForTest remove_redundant_labels(true);
  ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(true);
  EXPECT_FALSE(RuntimeEnabledFeatures::
                   AIPageContentLabelRemoveRedundantWholeWordMatchingEnabled());
  struct TestCase {
    const char* label;
    const char* text;
    bool remove_exact;
    bool remove_whole_word;
  };
  const TestCase cases[] = {
      {"Password", "Password", true, true},
      {"Password", "Enter your password", false, true},
      {"Password", "Password:", false, true},
      {"United States", "The United States of America", false, true},
      {"United States", "The United Stateside", false, false},
      {"Open", "open", false, true},
      {"lock", "currently unlocked", false, false},
      {"lock", "Please lock the door", false, true},
      {"lock", "unlocked; lock", false, true},
      {"sett", "Open settings", false, false},
      {"your password", "Enter your password here", false, true},
      {"password", "Password, please", false, true},
      {"Go", "Go ahead", false, true},
      {"CAF&#201;", "Un caf&#233; chaud", false, true},
      {"caf", "caf&#233;", false, false},
  };
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.label);
    SCOPED_TRACE(test_case.text);
    for (bool image : {false, true}) {
      SCOPED_TRACE(image);
      String html =
          image ? String("<img id='target' src='IMAGE' aria-label='") +
                      test_case.label + "' alt='" + test_case.text + "'>"
                : String("<button id='target' aria-label='") + test_case.label +
                      "'>" + test_case.text + "</button>";
      html.Replace("IMAGE", kSmallImage);
      frame_test_helpers::LoadHTMLString(
          helper_.LocalMainFrame(), html.Utf8(),
          url_test_helpers::ToKURL("http://foobar.com"));
      for (bool enabled : {false, true}) {
        SCOPED_TRACE(enabled);
        ScopedAIPageContentLabelRemoveRedundantWholeWordMatchingForTest
            matching(enabled);
        GetAIPageContentWithActionableElements();
        const auto* node = FindNodeBySelector("#target");
        ASSERT_TRUE(node);
        EXPECT_EQ(
            node->content_attributes->label.empty(),
            enabled ? test_case.remove_whole_word : test_case.remove_exact);
      }
    }
  }

  // Whole-word matching must not use text from a sibling or an embedded frame.
  for (const char* html :
       {"<button>Enter your password</button>"
        "<button id='target' aria-label='Password'>Other text</button>",
        R"(<button id='target' aria-label='Password'>
                <iframe srcdoc="Enter your password"></iframe></button>)"}) {
    SCOPED_TRACE(html);
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame(), html,
        url_test_helpers::ToKURL("http://foobar.com"));
    ScopedAIPageContentLabelRemoveRedundantWholeWordMatchingForTest matching(
        true);
    GetAIPageContentWithActionableElements();
    const auto* node = FindNodeBySelector("#target");
    ASSERT_TRUE(node);
    EXPECT_EQ(node->content_attributes->label, "Password");
  }
}

TEST_F(AIPageContentAgentTest, SVGRedundantRootText) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<svg id='target'><text y='20'>Visible</text></svg>",
      url_test_helpers::ToKURL("http://foobar.com"));
  for (bool additional : {false, true}) {
    SCOPED_TRACE(additional);
    ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
        additional);
    for (bool remove : {false, true}) {
      SCOPED_TRACE(remove);
      ScopedAIPageContentLabelRemoveRedundantForTest removal(remove);
      for (bool include_subtree : {false, true}) {
        SCOPED_TRACE(include_subtree);
        ScopedAIPageContentIncludeSVGSubtreeForTest subtree(include_subtree);
        for (bool actionable : {false, true}) {
          SCOPED_TRACE(actionable);
          auto options = GetAIPageContentOptionsForTest();
          if (actionable) {
            options->mode =
                mojom::blink::AIPageContentMode::kActionableElements;
          }
          GetAIPageContent(std::move(options));
          const auto* node = FindNodeBySelector("#target");
          ASSERT_TRUE(node);
          ASSERT_TRUE(node->content_attributes->svg_root_data);
          if (actionable && remove && include_subtree) {
            EXPECT_TRUE(
                node->content_attributes->svg_root_data->inner_text.empty());
          } else {
            EXPECT_EQ(node->content_attributes->svg_root_data->inner_text,
                      "Visible");
          }
          EXPECT_EQ(TreeContainsTextSubstring(*node, "Visible"),
                    include_subtree);
        }
      }
    }
  }
}

TEST_F(AIPageContentAgentTest, AdditionalSVGTextFallbacks) {
  ScopedAIPageContentLabelRemoveRedundantForTest removal(false);
  struct TestCase {
    const char* children;
    const char* rendered_text = "";
    const char* expected_label = "";
  };
  const TestCase cases[] = {
      {"<title>Chart</title>", "", "Chart"},
      {"<desc>Annual sales</desc>", "", "Annual sales"},
      {"<desc>Annual sales</desc><title>Chart</title>", "", "Chart"},
      {"<title> </title><desc>Annual sales</desc>", "", "Annual sales"},
      {"<title>First</title><title>Second</title>", "", "First"},
      {"<g><title>Nested</title><desc>Nested description</desc></g>"},
      {"<text y='20'>Visible</text>", "Visible"},
      // Keep visible text in the root when removal is disabled. The title
      // supplies the fallback label.
      {"<title>Chart</title><desc>Annual sales</desc><text "
       "y='20'>Visible</text>",
       "Visible", "Chart"},
  };
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.children);
    const String html =
        String("<svg id='target'>") + test_case.children + "</svg>";
    frame_test_helpers::LoadHTMLString(
        helper_.LocalMainFrame(), html.Utf8(),
        url_test_helpers::ToKURL("http://foobar.com"));
    const DOMNodeId target_id = GetDomNodeIdForSelector("#target");
    for (bool actionable : {false, true}) {
      for (bool enabled : {false, true}) {
        SCOPED_TRACE(actionable);
        SCOPED_TRACE(enabled);
        ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
            enabled);
        for (bool include_subtree : {false, true}) {
          SCOPED_TRACE(include_subtree);
          ScopedAIPageContentIncludeSVGSubtreeForTest svg_subtree(
              include_subtree);
          auto options = GetAIPageContentOptionsForTest();
          if (actionable) {
            options->mode =
                mojom::blink::AIPageContentMode::kActionableElements;
          }
          GetAIPageContent(std::move(options));
          const auto* node = FindNodeByDomNodeId(target_id);
          ASSERT_TRUE(node);
          ASSERT_TRUE(node->content_attributes->svg_root_data);
          const String expected_text = test_case.rendered_text;
          const String& actual_text =
              node->content_attributes->svg_root_data->inner_text;
          if (expected_text.empty()) {
            EXPECT_TRUE(actual_text.empty());
          } else {
            EXPECT_EQ(actual_text, expected_text);
          }
          const String expected_label =
              actionable && enabled ? test_case.expected_label : "";
          if (expected_label.empty()) {
            EXPECT_TRUE(node->content_attributes->label.empty());
          } else {
            EXPECT_EQ(node->content_attributes->label, expected_label);
          }

          // Check that the child nodes contain the visible text when enabled.
          // Otherwise, keep the text in the root.
          if (!String(test_case.rendered_text).empty()) {
            EXPECT_EQ(TreeContainsTextSubstring(*node, test_case.rendered_text),
                      include_subtree);
          }
          if (!include_subtree) {
            EXPECT_TRUE(node->children_nodes.empty());
          }
          if (!actionable) {
            EXPECT_TRUE(node->content_attributes->label.empty());
          }
        }
      }
    }
  }
}

TEST_F(AIPageContentAgentTest, SVGDescriptionWithARIALabel) {
  ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<svg id='target' aria-label='ARIA'><title>Chart</title>"
      "<desc>Annual sales</desc></svg>",
      url_test_helpers::ToKURL("http://foobar.com"));
  for (bool include_subtree : {false, true}) {
    SCOPED_TRACE(include_subtree);
    ScopedAIPageContentIncludeSVGSubtreeForTest svg_subtree(include_subtree);
    GetAIPageContentWithActionableElements();
    const auto* node = FindNodeBySelector("#target");
    ASSERT_TRUE(node);
    EXPECT_EQ(node->content_attributes->label, "ARIA");
    ASSERT_TRUE(node->content_attributes->svg_root_data);
    EXPECT_TRUE(node->content_attributes->svg_root_data->inner_text.empty());
  }
}

TEST_F(AIPageContentAgentTest, DisabledButton) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
         <button disabled>Text</button>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& button = *root.children_nodes.at(0);
  CheckHitTestableButNotInteractive(button);
  EXPECT_TRUE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      button.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kDisabled));
}

TEST_F(AIPageContentAgentTest, InertButton) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
         <button inert>Text</button>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& button = *root.children_nodes.at(0);
  ASSERT_TRUE(button.content_attributes->node_interaction_info);
  EXPECT_FALSE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_FALSE(button.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_TRUE(button.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_THAT(
      button.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone));
}

TEST_F(AIPageContentAgentTest,
       PointerEventsNoneControlsInViewportAndOffscreen) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <button id="btn_in" style="pointer-events: none;">In Viewport</button>
          <input id="input_in" style="pointer-events: none;" value="test">
          <a id="link_in" href="https://example.com" style="pointer-events: none;">Link</a>
          <div style="height: 5000px;"></div>
          <button id="btn_off" style="pointer-events: none;">Offscreen</button>
          <input id="input_off" style="pointer-events: none;" value="offscreen">
          <a id="link_off" href="https://example.com" style="pointer-events: none;">Off Link</a>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  for (const char* id : {"#btn_in", "#input_in", "#link_in", "#btn_off",
                         "#input_off", "#link_off"}) {
    const auto* node = FindNodeBySelector(id);
    ASSERT_TRUE(node) << id;
    ASSERT_TRUE(node->content_attributes->node_interaction_info) << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_disabled)
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info
                     ->document_scoped_z_order.has_value())
        << id;
    EXPECT_TRUE(node->content_attributes->node_interaction_info
                    ->clickability_reasons.empty())
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_focusable)
        << id;
    EXPECT_THAT(
        node->content_attributes->node_interaction_info
            ->interaction_disabled_reasons,
        testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone))
        << id;
  }
}

TEST_F(AIPageContentAgentTest, InertSubtreeNodes) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <div inert>
            <button id="inert_btn">Click</button>
            <input id="inert_input" type="text" value="text">
            <a id="inert_link" href="https://example.com">Link</a>
          </div>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  for (const char* id : {"#inert_btn", "#inert_input", "#inert_link"}) {
    const auto* node = FindNodeBySelector(id);
    ASSERT_TRUE(node) << id;
    ASSERT_TRUE(node->content_attributes->node_interaction_info) << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_disabled)
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info
                     ->document_scoped_z_order.has_value())
        << id;
    EXPECT_TRUE(node->content_attributes->node_interaction_info
                    ->clickability_reasons.empty())
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_focusable)
        << id;
    EXPECT_THAT(
        node->content_attributes->node_interaction_info
            ->interaction_disabled_reasons,
        testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone))
        << id;
  }
}

TEST_F(AIPageContentAgentTest, OffscreenDisabledFormControl) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <button id="btn_on" disabled>Onscreen Disabled</button>
          <div style="height: 5000px;"></div>
          <button id="btn_off" disabled>Offscreen Disabled</button>
          <input id="input_off" disabled value="offscreen">
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* btn_on = FindNodeBySelector("#btn_on");
  ASSERT_TRUE(btn_on);
  ASSERT_TRUE(btn_on->content_attributes->node_interaction_info);
  EXPECT_TRUE(btn_on->content_attributes->node_interaction_info->is_disabled);
  EXPECT_TRUE(btn_on->content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());
  EXPECT_THAT(btn_on->content_attributes->node_interaction_info
                  ->interaction_disabled_reasons,
              testing::ElementsAre(InteractionDisabledReason::kDisabled));

  for (const char* id : {"#btn_off", "#input_off"}) {
    const auto* node = FindNodeBySelector(id);
    ASSERT_TRUE(node) << id;
    ASSERT_TRUE(node->content_attributes->node_interaction_info) << id;
    EXPECT_TRUE(node->content_attributes->node_interaction_info->is_disabled)
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info
                     ->document_scoped_z_order.has_value())
        << id;
    EXPECT_TRUE(node->content_attributes->node_interaction_info
                    ->clickability_reasons.empty())
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_focusable)
        << id;
    EXPECT_THAT(node->content_attributes->node_interaction_info
                    ->interaction_disabled_reasons,
                testing::ElementsAre(InteractionDisabledReason::kDisabled))
        << id;
  }
}

TEST_F(AIPageContentAgentTest, AnchoredOffscreenCollapsedOverflow) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <div style="max-height: 0; overflow: hidden;">
            <button id="clipped_btn">Hidden button</button>
            <a id="clipped_link" href="https://example.com">Hidden link</a>
          </div>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  for (const char* id : {"#clipped_btn", "#clipped_link"}) {
    const auto* node = FindNodeBySelector(id);
    ASSERT_TRUE(node) << id;
    ASSERT_TRUE(node->content_attributes->node_interaction_info) << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info
                     ->document_scoped_z_order.has_value())
        << id;
    EXPECT_TRUE(node->content_attributes->node_interaction_info
                    ->clickability_reasons.empty())
        << id;
    EXPECT_FALSE(node->content_attributes->node_interaction_info->is_focusable)
        << id;
    EXPECT_THAT(
        node->content_attributes->node_interaction_info
            ->interaction_disabled_reasons,
        testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable))
        << id;
  }
}

TEST_F(AIPageContentAgentTest, UnspecializedPointerEventsNoneDivIsSkipped) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <div id="wrapper" style="pointer-events: none;">
            <p>Some text</p>
          </div>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  ExpectSelectorNotInApcOutput("#wrapper");
  EXPECT_TRUE(TreeContainsTextSubstring(ContentRootNode(), "Some text"));
}

TEST_F(AIPageContentAgentTest,
       SelectiveNodeIdModePointerEventsNoneNotAllocated) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body style="margin: 0;">
          <p id="p_none" style="pointer-events: none;">Text with pointer-events none</p>
          <button id="btn_actionable">Actionable button</button>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& p_node = *root.children_nodes.at(0);
  EXPECT_EQ(p_node.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kParagraph);
  ASSERT_TRUE(p_node.content_attributes->node_interaction_info);
  EXPECT_FALSE(p_node.content_attributes->dom_node_id.has_value());
  EXPECT_THAT(
      p_node.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone));

  const auto* btn = FindNodeBySelector("#btn_actionable");
  ASSERT_TRUE(btn);
  EXPECT_TRUE(btn->content_attributes->dom_node_id.has_value());
}

TEST_F(AIPageContentAgentTest, ActionablePseudoElements) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style> a::before { content: 'hello'; cursor: pointer;} </style>"
      "  <a href='#'></a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(ContentRootNode().children_nodes.size(), 1u);
  const auto& a = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(a.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(a, {ClickabilityReason::kCursorPointer});

  EXPECT_EQ(a.children_nodes.size(), 1u);
  const auto& before = *a.children_nodes[0];
  ASSERT_TRUE(before.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(before, {ClickabilityReason::kCursorPointer});
}

TEST_F(AIPageContentAgentTest, PseudoElementNotActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style> a::before { content: 'hello';} </style>"
      "  <a href='#'></a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(ContentRootNode().children_nodes.size(), 1u);

  const auto& a = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(a.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(a, {ClickabilityReason::kCursorPointer});

  EXPECT_EQ(a.children_nodes.size(), 1u);
  const auto& before = *a.children_nodes[0];
  ASSERT_TRUE(before.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(before);
}

TEST_F(AIPageContentAgentTest, PseudoElementNoPointerEvents) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style> a::before { content: 'hello'; pointer-events: none;} </style>"
      "  <a href='#'></a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(Content()->root_node->children_nodes.size(), 1u);

  const auto& a = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(a.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(a, {ClickabilityReason::kCursorPointer});

  EXPECT_EQ(a.children_nodes.size(), 1u);
  const auto& text = *a.children_nodes[0];
  CheckTextNode(text, "hello");
  EXPECT_FALSE(text.content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTest, AriaDisabled) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <section style='cursor: pointer' aria-disabled=true>
          <input type=text aria-disabled=false></input>
        </section>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  // aria-disabled is advisory, so the section keeps its normal clickability
  // signal while also reporting why an actor may want to avoid it.
  const auto& section = *root.children_nodes.at(0);
  CheckContainerNode(section);
  CheckHitTestableAndInteractive(section, {ClickabilityReason::kCursorPointer});
  EXPECT_FALSE(section.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      section.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kAriaDisabled));

  // The inherited reason is also advisory for descendants. A child-level
  // aria-disabled=false does not override the ancestor's true value.
  ASSERT_EQ(section.children_nodes.size(), 1u);
  const auto& input = *section.children_nodes.at(0);
  CheckHitTestableAndInteractive(input,
                                 {ClickabilityReason::kClickableControl});
  EXPECT_FALSE(input.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      input.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kAriaDisabled));
}

TEST_F(AIPageContentAgentTest, AriaHiddenInteractionReason) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <section aria-hidden=true>
          <button>Text</button>
        </section>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& section = *root.children_nodes.at(0);
  CheckContainerNode(section);
  ASSERT_EQ(section.children_nodes.size(), 1u);

  // aria-hidden is inherited, so the button carries the reason even though the
  // attribute is on its section ancestor.
  const auto& button = *section.children_nodes.at(0);
  CheckHitTestableAndInteractive(button,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kHoverPseudoClass});
  EXPECT_FALSE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      button.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kAriaHidden));
}

TEST_F(AIPageContentAgentTest, AriaPresentationalRoleInteractionReason) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <button role=presentation>Presentation</button>
        <button role=none>None</button>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);
  CheckTextNode(*root.children_nodes[1], " ");

  for (const wtf_size_t idx : {0u, 2u}) {
    const auto& button = root.children_nodes[idx];
    // role=presentation and role=none are synonymous ARIA roles.
    EXPECT_EQ(button->content_attributes->aria_role,
              ax::mojom::blink::Role::kNone);
    CheckHitTestableAndInteractive(*button,
                                   {ClickabilityReason::kClickableControl,
                                    ClickabilityReason::kHoverPseudoClass});
    EXPECT_FALSE(
        button->content_attributes->node_interaction_info->is_disabled);
    EXPECT_THAT(button->content_attributes->node_interaction_info
                    ->interaction_disabled_reasons,
                testing::UnorderedElementsAre(
                    InteractionDisabledReason::kAriaRolePresentational));
  }
}

TEST_F(AIPageContentAgentTest, DisabledInheritance) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <form>
          <fieldset disabled>
            <button type="submit"></button>
          </fieldset>
        </form>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes.at(0);
  CheckHitTestableButNotInteractive(form);
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& fieldset = *form.children_nodes.at(0);
  CheckHitTestableButNotInteractive(fieldset);
  ASSERT_EQ(fieldset.children_nodes.size(), 1u);
  EXPECT_TRUE(fieldset.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      fieldset.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kDisabled));

  const auto& button = *fieldset.children_nodes.at(0);
  CheckHitTestableButNotInteractive(button);
  EXPECT_TRUE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(
      button.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::UnorderedElementsAre(InteractionDisabledReason::kDisabled));
}

TEST_F(AIPageContentAgentTest, Fieldset) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <form>
          <fieldset>
            <button type="submit"></button>
          </fieldset>
        </form>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& form = *root.children_nodes.at(0);
  CheckHitTestableButNotInteractive(form);
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& fieldset = *form.children_nodes.at(0);
  CheckHitTestableButNotInteractive(fieldset);
}

TEST_F(AIPageContentAgentTest, FieldsetLegend) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <fieldset>
          <legend><span>Shipping</span> address</legend>
          <legend>Second legend</legend>
          <input type="text">
        </fieldset>
        <fieldset>
          <legend><h3>Heading inside legend</h3></legend>
        </fieldset>
        <fieldset>
          <legend style="display: none">Display none</legend>
          <legend style="visibility: hidden">Visibility hidden</legend>
        </fieldset>
        <legend>Orphan legend</legend>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 4u);

  const auto& fieldset1 = *root.children_nodes.at(0);
  CheckFormControlNode(fieldset1, mojom::blink::FormControlType::kFieldset);
  ASSERT_EQ(fieldset1.children_nodes.size(), 3u);
  const auto& legend1 = *fieldset1.children_nodes.at(0);
  CheckLabelNode(legend1);
  ASSERT_EQ(legend1.children_nodes.size(), 2u);
  CheckContainerNode(*legend1.children_nodes.at(0));
  ASSERT_EQ(legend1.children_nodes.at(0)->children_nodes.size(), 1u);
  CheckTextNode(*legend1.children_nodes.at(0)->children_nodes.at(0),
                "Shipping");
  CheckTextNode(*legend1.children_nodes.at(1), " address");

  const auto& second_legend = *fieldset1.children_nodes.at(1);
  CheckLabelWithText(second_legend, "Second legend");

  CheckFormControlNode(*fieldset1.children_nodes.at(2),
                       mojom::blink::FormControlType::kInputText);

  const auto& fieldset2 = *root.children_nodes.at(1);
  ASSERT_EQ(fieldset2.children_nodes.size(), 1u);
  const auto& legend2 = *fieldset2.children_nodes.at(0);
  CheckLabelNode(legend2);
  EXPECT_FALSE(legend2.content_attributes->aria_role.has_value());
  ASSERT_EQ(legend2.children_nodes.size(), 1u);
  CheckHeadingNode(*legend2.children_nodes.at(0));
  ASSERT_EQ(legend2.children_nodes.at(0)->children_nodes.size(), 1u);
  CheckTextNode(*legend2.children_nodes.at(0)->children_nodes.at(0),
                "Heading inside legend");

  // Invisible <legend> elements are omitted.
  const auto& fieldset3 = *root.children_nodes.at(2);
  EXPECT_TRUE(fieldset3.children_nodes.empty());

  const auto& orphan_legend = *root.children_nodes.at(3);
  CheckLabelWithText(orphan_legend, "Orphan legend");
  EXPECT_FALSE(orphan_legend.content_attributes->aria_role.has_value());
}

TEST_F(AIPageContentAgentTest, LabelAndCaptionUseLabelAttributeType) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <label for="name">Name</label>
        <input id="name" type="text">
        <table>
          <caption>Users</caption>
          <tr><td>Ada</td></tr>
        </table>
        <figure>
          <figcaption>Figure caption</figcaption>
        </figure>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 5u);

  const auto& label = *root.children_nodes.at(0);
  CheckLabelWithText(label, "Name");
  EXPECT_FALSE(label.content_attributes->aria_role.has_value());

  CheckTextNode(*root.children_nodes.at(1), " ");

  const auto& table = *root.children_nodes.at(3);
  ASSERT_EQ(table.children_nodes.size(), 2u);
  const auto& caption = *table.children_nodes.at(0);
  CheckLabelWithText(caption, "Users");
  EXPECT_FALSE(caption.content_attributes->aria_role.has_value());

  const auto& figure = *root.children_nodes.at(4);
  ASSERT_EQ(figure.children_nodes.size(), 1u);
  const auto& figcaption = *figure.children_nodes.at(0);
  CheckLabelWithText(figcaption, "Figure caption");
  EXPECT_FALSE(figcaption.content_attributes->aria_role.has_value());
}

TEST_F(AIPageContentAgentTest, LabelTagsWithExplicitAriaRoles) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <label role="checkbox">Agree</label>
        <legend role="heading">Section</legend>
        <figcaption role="region">Summary</figcaption>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  // ARIA control roles take precedence as kFormControl.
  const auto& aria_checkbox = *root.children_nodes.at(0);
  CheckFormControlNode(aria_checkbox,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_EQ(aria_checkbox.content_attributes->aria_role,
            ax::mojom::blink::Role::kCheckBox);

  // Non-control ARIA roles keep kLabel alongside explicit aria_role.
  const auto& aria_heading = *root.children_nodes.at(1);
  CheckLabelWithText(aria_heading, "Section");
  EXPECT_EQ(aria_heading.content_attributes->aria_role,
            ax::mojom::blink::Role::kHeading);

  const auto& aria_region = *root.children_nodes.at(2);
  CheckLabelWithText(aria_region, "Summary");
  EXPECT_EQ(aria_region.content_attributes->aria_role,
            ax::mojom::blink::Role::kRegion);
}

TEST_F(AIPageContentAgentTest, FieldsetLegendOffscreenAndDisabled) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <fieldset disabled style="position: absolute; top: 2000px">
          <legend>Enabled section <input type="text"></legend>
          <input type="text">
        </fieldset>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& fieldset = *root.children_nodes.at(0);
  CheckFormControlNode(fieldset, mojom::blink::FormControlType::kFieldset);
  ASSERT_EQ(fieldset.children_nodes.size(), 2u);

  const auto& legend = *fieldset.children_nodes.at(0);
  CheckLabelNode(legend);
  ASSERT_TRUE(legend.content_attributes->geometry);
  EXPECT_TRUE(
      legend.content_attributes->geometry->visible_bounding_box.IsEmpty());
  ASSERT_EQ(legend.children_nodes.size(), 2u);
  CheckTextNode(*legend.children_nodes.at(0), "Enabled section ");

  // Per HTML spec, controls inside a disabled <fieldset>'s first <legend> are
  // not disabled, while controls outside it are disabled.
  const auto& legend_input = *legend.children_nodes.at(1);
  CheckFormControlNode(legend_input, mojom::blink::FormControlType::kInputText);
  ASSERT_TRUE(legend_input.content_attributes->node_interaction_info);
  EXPECT_FALSE(
      legend_input.content_attributes->node_interaction_info->is_disabled);

  const auto& disabled_input = *fieldset.children_nodes.at(1);
  CheckFormControlNode(disabled_input,
                       mojom::blink::FormControlType::kInputText);
  ASSERT_TRUE(disabled_input.content_attributes->node_interaction_info);
  EXPECT_TRUE(
      disabled_input.content_attributes->node_interaction_info->is_disabled);
}

TEST_F(AIPageContentAgentTest, FieldsetLegendDefaultModeAndKillswitch) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <fieldset>
          <legend>Contact info</legend>
        </fieldset>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();
  {
    const auto& root = ContentRootNode();
    ASSERT_EQ(root.children_nodes.size(), 1u);
    const auto& fieldset = *root.children_nodes.at(0);
    ASSERT_EQ(fieldset.children_nodes.size(), 1u);
    CheckLabelWithText(*fieldset.children_nodes.at(0), "Contact info");
  }

  ScopedAIPageContentIncludeLabelForTest disable_label(false);
  GetAIPageContent();
  {
    const auto& root = ContentRootNode();
    ASSERT_EQ(root.children_nodes.size(), 1u);
    const auto& fieldset = *root.children_nodes.at(0);
    ASSERT_EQ(fieldset.children_nodes.size(), 1u);
    CheckTextNode(*fieldset.children_nodes.at(0), "Contact info");
  }

  GetAIPageContentWithActionableElements();
  {
    const auto& root = ContentRootNode();
    ASSERT_EQ(root.children_nodes.size(), 1u);
    const auto& fieldset = *root.children_nodes.at(0);
    ASSERT_EQ(fieldset.children_nodes.size(), 1u);
    const auto& legend = *fieldset.children_nodes.at(0);
    CheckContainerNode(legend);
    ASSERT_EQ(legend.children_nodes.size(), 1u);
    CheckTextNode(*legend.children_nodes.at(0), "Contact info");
  }
}

TEST_F(AIPageContentAgentTest, ShadowDOMInInput) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <input type=range></input>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& input = *root.children_nodes.at(0);
  ASSERT_TRUE(input.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(input,
                                 {ClickabilityReason::kClickableControl});

  EXPECT_NE(input.children_nodes.size(), 0u);
  const auto& shadow_div = *input.children_nodes.at(0);
  CheckHitTestableButNotInteractive(shadow_div);
}

TEST_F(AIPageContentAgentTest, DisabledOption) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <select>
          <option value="banana">Banana</option>
          <option value="cherry" disabled>Cherry</option>
        </select>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& select = *root.children_nodes.at(0);
  CheckFormControlNode(select, mojom::blink::FormControlType::kSelectOne);

  const auto& options =
      select.content_attributes->form_control_data->select_options;
  ASSERT_EQ(options.size(), 2u);

  const auto& banana = *options.at(0);
  EXPECT_EQ(banana.value, "banana");
  EXPECT_FALSE(banana.disabled);

  const auto& cherry = *options.at(1);
  EXPECT_EQ(cherry.value, "cherry");
  EXPECT_TRUE(cherry.disabled);
}

TEST_F(AIPageContentAgentTest, AriaRole) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <div role="button">hello</div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& button = *root.children_nodes.at(0);
  ASSERT_TRUE(button.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(button, {ClickabilityReason::kAriaRole});
  EXPECT_EQ(button.content_attributes->aria_role,
            ax::mojom::blink::Role::kButton);
}

TEST_F(AIPageContentAgentTest, UnknownAriaRoleIsOmitted) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <button id="missing">Missing role</button>
        <button id="empty" role="">Empty role</button>
        <button id="invalid" role="invalid-role">Invalid role</button>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // Native buttons remain actionable, but their implicit role must not be
  // serialized as an explicit ARIA role, including when parsing fails.
  for (const char* selector : {"#missing", "#empty", "#invalid"}) {
    SCOPED_TRACE(selector);
    const auto* node = FindNodeBySelector(selector);
    ASSERT_TRUE(node);
    EXPECT_FALSE(node->content_attributes->aria_role.has_value());
    ASSERT_TRUE(node->content_attributes->node_interaction_info);
    EXPECT_THAT(
        node->content_attributes->node_interaction_info->clickability_reasons,
        testing::Not(testing::Contains(ClickabilityReason::kAriaRole)));
  }
}

TEST_F(AIPageContentAgentTest, AriaRoleUsesFirstValidToken) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(<div id="button" role="invalid-role BUTTON link">Hello</div>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // Skip invalid tokens and preserve the first recognized role regardless of
  // case. Later valid tokens must not override it.
  const auto* button = FindNodeBySelector("#button");
  ASSERT_TRUE(button);
  EXPECT_EQ(button->content_attributes->aria_role,
            ax::mojom::blink::Role::kButton);
  CheckHitTestableAndInteractive(*button, {ClickabilityReason::kAriaRole});
}

TEST_F(AIPageContentAgentTest,
       ActionableModeKeepsInteractiveContainersButDropsEmptySpan) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <div id="outer" onclick="void(0)">
          <div id="option" role="option">
            <span id="empty"></span>
          </div>
        </div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // The outer wrapper has a click handler, so actionable mode should keep it
  // as a generic container with click-event metadata.
  const mojom::blink::AIPageContentNode* outer = FindNodeBySelector("#outer");
  ASSERT_TRUE(outer);
  CheckContainerNode(*outer);
  ASSERT_TRUE(outer->content_attributes->node_interaction_info);
  EXPECT_THAT(
      outer->content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(ClickabilityReason::kClickEvents));

  // The inner wrapper has role=option. APC still uses a generic container
  // here, but actionable mode should preserve the node because the ARIA role
  // makes it interactive.
  const mojom::blink::AIPageContentNode* option = FindNodeBySelector("#option");
  ASSERT_TRUE(option);
  CheckContainerNode(*option);
  EXPECT_EQ(option->content_attributes->aria_role,
            ax::mojom::blink::Role::kListBoxOption);
  ASSERT_TRUE(option->content_attributes->node_interaction_info);
  EXPECT_THAT(
      option->content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(ClickabilityReason::kAriaRole));

  // The span has no text and no interactive signal, so APC should flatten it
  // away instead of emitting an empty wrapper node.
  ExpectSelectorNotInApcOutput("#empty");
}

TEST_F(AIPageContentAgentTest, LabelNotActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <input type='checkbox' id='myCheckbox' />
          <label for='myCheckbox' style='pointer-events: none;'>Check me!</label>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  const auto& button = *root.children_nodes.at(0);
  ASSERT_TRUE(button.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(button,
                                 {ClickabilityReason::kClickableControl});

  CheckTextNode(*root.children_nodes.at(1), " ");

  const auto& label = *root.children_nodes.at(2);
  ASSERT_TRUE(label.content_attributes->node_interaction_info);
  EXPECT_FALSE(label.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_TRUE(label.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_THAT(
      label.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone));
  EXPECT_EQ(*label.content_attributes->label_for_dom_node_id,
            button.content_attributes->dom_node_id);
}

TEST_F(AIPageContentAgentTest, SelectLabelNotActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <label for="fruit-select">Choose a fruit:</label>
          <select id="fruit-select" name="fruits">
            <option value="">--Please choose an option--</option>
            <option value="apple">Apple</option>
            <option value="banana">Banana</option>
          </select>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 3u);

  const auto& label = *root.children_nodes.at(0);
  ASSERT_TRUE(label.content_attributes->node_interaction_info);
  CheckHitTestableButNotInteractive(label);

  CheckTextNode(*root.children_nodes.at(1), " ");

  const auto& select = *root.children_nodes.at(2);
  ASSERT_TRUE(select.content_attributes->node_interaction_info);
  CheckHitTestableAndInteractive(select,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kHoverPseudoClass});
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonClickableControl) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><button id='testButton'>Click Me</button></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& button_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(button_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      button_node.content_attributes->node_interaction_info
          ->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kClickableControl));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonClickEvents) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div id='testDiv'>Clickable</div>"
      "<script>document.getElementById('testDiv').onclick = "
      "function(){};</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kClickEvents));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonMouseOver) {
  // An element with a mouseover event listener.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div id='testDiv'>Mouse Events</div>"
      "<script>"
      "  const div = document.getElementById('testDiv');"
      "  div.onmouseover = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::AllOf(
          testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseOver),
          testing::Not(testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseEnter))));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonMouseEnter) {
  // An element with a mouseenter event listener.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div id='testDiv'>Mouse Events</div>"
      "<script>"
      "  const div = document.getElementById('testDiv');"
      "  div.onmouseenter = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::AllOf(
          testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseEnter),
          testing::Not(testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseOver))));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonMouseOverAndEnter) {
  // An element with both mouseover and mouseenter event listeners.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div id='testDiv'>Mouse Events</div>"
      "<script>"
      "  const div = document.getElementById('testDiv');"
      "  div.onmouseover = function(){};"
      "  div.onmouseenter = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::AllOf(
          testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseEnter),
          testing::Contains(
              mojom::blink::AIPageContentClickabilityReason::kMouseOver)));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonMouseClick) {
  // An element with various mouse event listeners.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div id='testDiv'>Mouse Events</div>"
      "<script>"
      "  const div = document.getElementById('testDiv');"
      "  div.onmousedown = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kMouseClick));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonKeyEvents) {
  // An element with keyboard event listeners.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><input type='text' id='testInput'>"
      "<script>"
      "  const input = document.getElementById('testInput');"
      "  input.onkeydown = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& input_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(input_node.content_attributes->node_interaction_info);
  EXPECT_THAT(input_node.content_attributes->node_interaction_info
                  ->clickability_reasons,
              testing::Contains(
                  mojom::blink::AIPageContentClickabilityReason::kKeyEvents));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonEditable) {
  // A div with contenteditable attribute.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div contenteditable='true'>Editable Content</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kEditable));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonCursorPointer) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div style='cursor: pointer;'>Pointer Cursor</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kCursorPointer));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonAriaRole) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body><div role='link'>ARIA Link</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_EQ(div_node.content_attributes->aria_role,
            ax::mojom::blink::Role::kLink);
  EXPECT_THAT(
      div_node.content_attributes->node_interaction_info->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kAriaRole));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonMultipleReasons) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "<button id='multiReasonBtn' contenteditable='true' style='cursor: "
      "pointer;' role='menuitem'>"
      "Multi-Reason Button"
      "</button>"
      "<script>"
      "  const btn = document.getElementById('multiReasonBtn');"
      "  btn.onclick = function(){};"
      "  btn.onmouseover = function(){};"
      "  btn.onmouseup = function(){};"
      "  btn.onkeydown = function(){};"
      "</script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& button_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(button_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      button_node.content_attributes->node_interaction_info
          ->clickability_reasons,
      testing::UnorderedElementsAre(
          mojom::blink::AIPageContentClickabilityReason::kClickableControl,
          mojom::blink::AIPageContentClickabilityReason::kClickEvents,
          mojom::blink::AIPageContentClickabilityReason::kMouseOver,
          mojom::blink::AIPageContentClickabilityReason::kMouseClick,
          mojom::blink::AIPageContentClickabilityReason::kKeyEvents,
          mojom::blink::AIPageContentClickabilityReason::kEditable,
          mojom::blink::AIPageContentClickabilityReason::kCursorPointer,
          mojom::blink::AIPageContentClickabilityReason::kHoverPseudoClass,
          mojom::blink::AIPageContentClickabilityReason::kAriaRole));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonNoReasons) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body><div>Plain Div</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);
  EXPECT_TRUE(div_node.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTest, AriaHasPopup) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div aria-haspopup=true>Plain Div</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);

  const auto& interaction_info =
      *div_node.content_attributes->node_interaction_info;
  EXPECT_THAT(
      interaction_info.clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kAriaHasPopup));
}

TEST_F(AIPageContentAgentTest, AriaExpandedTrue) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div aria-expanded=true>Plain Div</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);

  const auto& interaction_info =
      *div_node.content_attributes->node_interaction_info;
  EXPECT_THAT(
      interaction_info.clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kAriaExpandedTrue));
}

TEST_F(AIPageContentAgentTest, AriaExpandedFalse) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body><div aria-expanded=false>Plain Div</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);

  const auto& interaction_info =
      *div_node.content_attributes->node_interaction_info;
  EXPECT_THAT(
      interaction_info.clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kAriaExpandedFalse));
}

TEST_F(AIPageContentAgentTest, ClickabilityReasonAriaToggleAndSelectable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <button aria-pressed="false">Toggle Button</button>
        <div role="checkbox" aria-checked="mixed">Toggle Checkbox</div>
        <div role="option" aria-selected="false">Selectable Option</div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& pressed_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(pressed_node.content_attributes->node_interaction_info);
  EXPECT_THAT(pressed_node.content_attributes->node_interaction_info
                  ->clickability_reasons,
              testing::Contains(
                  mojom::blink::AIPageContentClickabilityReason::kAriaToggle));

  const auto& checked_node = *ContentRootNode().children_nodes[1];
  ASSERT_TRUE(checked_node.content_attributes->node_interaction_info);
  EXPECT_THAT(checked_node.content_attributes->node_interaction_info
                  ->clickability_reasons,
              testing::Contains(
                  mojom::blink::AIPageContentClickabilityReason::kAriaToggle));

  const auto& selected_node = *ContentRootNode().children_nodes[2];
  ASSERT_TRUE(selected_node.content_attributes->node_interaction_info);
  EXPECT_THAT(
      selected_node.content_attributes->node_interaction_info
          ->clickability_reasons,
      testing::Contains(
          mojom::blink::AIPageContentClickabilityReason::kAriaSelectable));
}

TEST_F(AIPageContentAgentTest, Autocomplete) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(<body>
      <input>
      <input autocomplete=off>
      <input autocomplete=on>
      <input aria-autocomplete>
      <input aria-autocomplete=none>
      <input aria-autocomplete=list>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  const bool kExpected[] = {
      false,  // no attribute
      false,  // disabled
      true,
      false,  // empty
      false,  // disabled
      true,
  };

  GetAIPageContentWithActionableElements();

  ASSERT_EQ(ContentRootNode().children_nodes.size(),
            std::size(kExpected) * 2 - 1);
  for (int i = 0; bool expected : kExpected) {
    SCOPED_TRACE(i);

    const auto& input_node = *ContentRootNode().children_nodes[i * 2];
    ASSERT_TRUE(input_node.content_attributes->node_interaction_info);
    const auto& interaction_info =
        *input_node.content_attributes->node_interaction_info;

    EXPECT_THAT(
        interaction_info.clickability_reasons,
        testing::Contains(
            mojom::blink::AIPageContentClickabilityReason::kAutocomplete)
            .Times(expected));

    ++i;
  }
}

TEST_F(AIPageContentAgentTest, TabIndex) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body><div tabindex=0>Plain Div</div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& div_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(div_node.content_attributes->node_interaction_info);

  const auto& interaction_info =
      *div_node.content_attributes->node_interaction_info;
  EXPECT_THAT(interaction_info.clickability_reasons,
              testing::Contains(
                  mojom::blink::AIPageContentClickabilityReason::kTabIndex));
}

TEST_F(AIPageContentAgentTest, IsTabbable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <button tabindex="-1">Programmatic Focus</button>
        <div tabindex="0">Tab Stop</div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& focusable_only_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(focusable_only_node.content_attributes->node_interaction_info);
  const auto& focusable_only_interaction_info =
      *focusable_only_node.content_attributes->node_interaction_info;
  EXPECT_TRUE(focusable_only_interaction_info.is_focusable);
  EXPECT_FALSE(focusable_only_interaction_info.is_tabbable);

  const auto& tabbable_node = *ContentRootNode().children_nodes[1];
  ASSERT_TRUE(tabbable_node.content_attributes->node_interaction_info);
  const auto& tabbable_interaction_info =
      *tabbable_node.content_attributes->node_interaction_info;
  EXPECT_TRUE(tabbable_interaction_info.is_focusable);
  EXPECT_TRUE(tabbable_interaction_info.is_tabbable);
}

TEST_F(AIPageContentAgentTest, HasAriaActivedescendant) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <div role="listbox" tabindex="0" aria-activedescendant="active-option">
          <div id="active-option" role="option">Active Option</div>
        </div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& listbox_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(listbox_node.content_attributes->node_interaction_info);
  EXPECT_TRUE(listbox_node.content_attributes->node_interaction_info
                  ->has_aria_activedescendant);
}

TEST_F(AIPageContentAgentTest, AriaActionTargetNodeIds) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <div role="tab" tabindex="0" aria-actions="close-action">
          Closable Tab
          <button id="close-action">Close</button>
        </div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& tab_node = *ContentRootNode().children_nodes[0];
  ASSERT_TRUE(tab_node.content_attributes->node_interaction_info);
  ASSERT_EQ(tab_node.content_attributes->node_interaction_info
                ->aria_action_target_node_ids.size(),
            1u);

  const auto& close_button_node = *tab_node.children_nodes[1];
  ASSERT_TRUE(close_button_node.content_attributes->dom_node_id.has_value());
  EXPECT_EQ(tab_node.content_attributes->node_interaction_info
                ->aria_action_target_node_ids[0],
            *close_button_node.content_attributes->dom_node_id);
}

TEST_F(AIPageContentAgentTest, ClipPathCircle) {
  // The <div> element is clipped to a small circle.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          div {
            position: absolute;
            top: 0;
            left: 0;
            width: 100px;
            height: 100px;
            background: red;
            clip-path: circle(20%);
          }
        </style>
        <div onclick=console.log(1)></div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];

  CheckGeometry(div_node, gfx::Rect(30, 30, 40, 40), gfx::Rect(30, 30, 40, 40));
}

TEST_F(AIPageContentAgentTest, ClipPathEllipse) {
  // The <div> element is clipped to an ellipse.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          div {
            position: absolute;
            top: 0;
            left: 0;
            width: 100px;
            height: 100px;
            background: red;
            clip-path: ellipse(20px 50px);
          }
        </style>
        <div onclick=console.log(1)></div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];

  CheckGeometry(div_node, gfx::Rect(30, 0, 40, 100), gfx::Rect(30, 0, 40, 100));
}

TEST_F(AIPageContentAgentTest, ClipPathCircleHalf) {
  // Only the bottom half of the circle is within the viewport.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          div {
            position: absolute;
            top: -50px;
            left: 0;
            width: 100px;
            height: 100px;
            background: red;
            clip-path: circle(20%);
          }
        </style>
        <div onclick=console.log(1)></div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];

  CheckGeometry(div_node, gfx::Rect(30, -20, 40, 40), gfx::Rect(30, 0, 40, 20));
}

TEST_F(AIPageContentAgentTest, ClipPathEmpty) {
  // The entire <div> element is clipped.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          body { margin: 0; }
          div {
            position: absolute;
            top: 200px;
            left: 300px;
            width: 100px;
            height: 100px;
            background: red;
            clip-path: circle(0 at left top);
          }
        </style>
        <div onclick=console.log(1)></div>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];

  const auto& geometry = *div_node.content_attributes->geometry;
  EXPECT_TRUE(geometry.outer_bounding_box.IsEmpty());
  EXPECT_TRUE(geometry.visible_bounding_box.IsEmpty());
}

TEST_F(AIPageContentAgentTest, InlineWithFloatAndInlineContentGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <body>
        <style>
          body { margin: 0; font: 10px/10px Ahem; }
          a { position: absolute; top: 0; left: 0; color: black; }
          #floater { float: left; width: 30px; height: 10px; background: #ccc; }
        </style>
        <a id="target" href="#"><span id="floater"></span>XX</a>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* anchor_element = document->getElementById(AtomicString("target"));
  ASSERT_TRUE(anchor_element);
  LayoutObject* anchor_layout_object = anchor_element->GetLayoutObject();
  ASSERT_TRUE(anchor_layout_object);
  const auto* anchor_box =
      DynamicTo<LayoutBoxModelObject>(anchor_layout_object);
  ASSERT_TRUE(anchor_box);

  const mojom::blink::AIPageContentNode* anchor_node =
      FindNodeBySelector("#target");

  ASSERT_TRUE(anchor_node);
  ASSERT_TRUE(anchor_node->content_attributes->geometry);
  const auto& anchor_geometry = *anchor_node->content_attributes->geometry;

  EXPECT_EQ(gfx::Rect(0, 0, 50, 10), anchor_geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 50, 10), anchor_geometry.visible_bounding_box);

  const mojom::blink::AIPageContentNode* floater_node =
      FindNodeBySelector("#floater");
  ASSERT_TRUE(floater_node);
  ASSERT_TRUE(floater_node->content_attributes->geometry);
  const auto& floater_geometry = *floater_node->content_attributes->geometry;

  EXPECT_EQ(gfx::Rect(0, 0, 30, 10), floater_geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 30, 10), floater_geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest, ActionableModeKeepsContainerQuadGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <details id="wrapper">
          <summary>Expandable</summary>
          Contents.
        </details>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* wrapper_element = document->getElementById(AtomicString("wrapper"));
  ASSERT_TRUE(wrapper_element);
  DOMNodeId wrapper_dom_node_id = DOMNodeIds::IdForNode(wrapper_element);

  const auto* wrapper_node = FindNodeByDomNodeId(wrapper_dom_node_id);
  ASSERT_TRUE(wrapper_node);
  CheckContainerNode(*wrapper_node);
  ASSERT_TRUE(wrapper_node->content_attributes->geometry);
  const auto& geometry = *wrapper_node->content_attributes->geometry;

  LayoutObject* wrapper_layout_object = wrapper_element->GetLayoutObject();
  ASSERT_TRUE(wrapper_layout_object);
  const auto* wrapper_box =
      DynamicTo<LayoutBoxModelObject>(wrapper_layout_object);
  ASSERT_TRUE(wrapper_box);

  EXPECT_EQ(gfx::Rect(0, 0, 1000, 10), geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 1000, 10), geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest, InlineWithFloatInlineBoxUnionGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="inline-float-union">
          <span id="inline-wrapper">
            <span id="floated" class="inner-float">1</span>
            <span id="inline-box" style="display:inline-block; width: 4px; height: 20px;">2</span>
          </span>
        </a>
        <style>
          .inner-float {
            width: 20px;
            height: 20px;
            display: block;
            float: left;
          }
        </style>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);

  // As there is no clipping for either node, the outer box == visible box.

  {
    const auto* anchor_node = FindNodeBySelector("#inline-float-union");
    ASSERT_TRUE(anchor_node);
    ASSERT_TRUE(anchor_node->content_attributes);
    ASSERT_TRUE(anchor_node->content_attributes->geometry);

    const auto& anchor_geometry = *anchor_node->content_attributes->geometry;
    EXPECT_EQ(anchor_geometry.outer_bounding_box,
              anchor_geometry.visible_bounding_box);
  }

  {
    const auto* container_node = FindNodeBySelector("#inline-wrapper");
    ASSERT_TRUE(container_node);
    ASSERT_TRUE(container_node->content_attributes);
    ASSERT_TRUE(container_node->content_attributes->geometry);
    const auto& container_geometry =
        *container_node->content_attributes->geometry;
    EXPECT_EQ(container_geometry.outer_bounding_box,
              container_geometry.visible_bounding_box);
  }
}

TEST_F(AIPageContentAgentTest, InlineWithOnlyFloatGeometry) {
  // An inline anchor with no inline text content but containing a floated
  // descendant should not inherit geometry from the float.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          body { margin: 0; }
          a { position: absolute; left: 0; top: 0; }
          #floater { float: left; width: 20px; height: 10px; background: #000; }
        </style>
        <a href="#"><span><span id="floater"></span></span></a>
      </body>)",
      url_test_helpers::ToKURL("http://example.com"));

  // Use actionable mode so the anchor is included in the APC tree.
  GetAIPageContentWithActionableElements();

  // Find the first node that has anchor data (iterative DFS, no std::function).
  const auto& root = ContentRootNode();
  const mojom::blink::AIPageContentNode* anchor_node = nullptr;
  Vector<const mojom::blink::AIPageContentNode*> stack;
  stack.push_back(&root);
  while (!stack.empty()) {
    const auto* node = stack.back();
    stack.pop_back();
    if (node->content_attributes && node->content_attributes->anchor_data) {
      anchor_node = node;
      break;
    }
    // Push children in reverse so traversal order matches natural order.
    for (wtf_size_t i = node->children_nodes.size(); i > 0; --i) {
      stack.push_back(node->children_nodes[i - 1].get());
    }
  }
  ASSERT_TRUE(anchor_node);

  ASSERT_TRUE(anchor_node->content_attributes->geometry);
  const auto& anchor_geom = *anchor_node->content_attributes->geometry;

  // Inline elements that keep their own fragment should retain geometry even
  // when their only ink comes from a floating descendant.
  EXPECT_EQ(anchor_geom.outer_bounding_box, gfx::Rect(0, 0, 20, 10));
  EXPECT_EQ(anchor_geom.visible_bounding_box, gfx::Rect(0, 0, 20, 10));
}

TEST_F(AIPageContentAgentTest, StructuralWrapperWithoutPaintGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="wrapper" href="#" style="position: relative; display: inline-block;">
          <span id="child" style="position: absolute; left: 0; top: 0;
                                   width: 10px; height: 10px;
                                   background: black; color: white;">X</span>
        </a>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  auto* wrapper_node = FindNodeBySelector("#wrapper");
  ASSERT_TRUE(wrapper_node);
  EXPECT_TRUE(wrapper_node->content_attributes->anchor_data);
  ASSERT_TRUE(wrapper_node->content_attributes->geometry);
  const auto& wrapper_geometry = *wrapper_node->content_attributes->geometry;
  ASSERT_EQ(wrapper_geometry.fragment_visible_bounding_boxes.size(), 1u);

  auto* child_node = FindNodeBySelector("#child");
  ASSERT_TRUE(child_node);
  ASSERT_TRUE(child_node->content_attributes->geometry);
  const auto& child_geometry = *child_node->content_attributes->geometry;
  EXPECT_FALSE(child_geometry.visible_bounding_box.IsEmpty());
  EXPECT_FALSE(child_geometry.outer_bounding_box.IsEmpty());
  EXPECT_EQ(wrapper_geometry.outer_bounding_box,
            child_geometry.outer_bounding_box);
  EXPECT_EQ(wrapper_geometry.visible_bounding_box,
            child_geometry.visible_bounding_box);
  EXPECT_EQ(wrapper_geometry.fragment_visible_bounding_boxes[0],
            child_geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest,
       NonActionableZeroAreaContainerUsesChildGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <article id="container" style="position: relative; width: 0;
                                       height: 0;">
          <button id="child" style="position: absolute; left: 10px; top: 20px;
                                    width: 20px; height: 10px;">X</button>
        </article>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  const auto* container = FindNodeBySelector("#container");
  const auto* child = FindNodeBySelector("#child");
  ASSERT_TRUE(container);
  ASSERT_TRUE(child);
  ASSERT_TRUE(container->content_attributes->geometry);
  ASSERT_TRUE(child->content_attributes->geometry);
  // The article is included for its structure, not because it is actionable.
  EXPECT_FALSE(container->content_attributes->node_interaction_info);

  const auto& container_geometry = *container->content_attributes->geometry;
  const auto& child_geometry = *child->content_attributes->geometry;
  // Ensure equality cannot pass because both source and repaired boxes are
  // empty.
  EXPECT_FALSE(child_geometry.outer_bounding_box.IsEmpty());
  EXPECT_FALSE(child_geometry.visible_bounding_box.IsEmpty());
  EXPECT_EQ(container_geometry.outer_bounding_box,
            child_geometry.outer_bounding_box);
  EXPECT_EQ(container_geometry.visible_bounding_box,
            child_geometry.visible_bounding_box);
  EXPECT_THAT(container_geometry.fragment_visible_bounding_boxes,
              testing::ElementsAre(child_geometry.visible_bounding_box));
}

TEST_F(AIPageContentAgentTest,
       ZeroAreaAnchorsUseVisibleOutOfFlowChildrenAsFragments) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="float" href="#" class="zero">
          <span id="float-child-1" class="float-child" onclick="void(0)">A</span>
          <span id="float-child-2" class="float-child" onclick="void(0)">B</span>
        </a>
        <a id="absolute" href="#" class="zero">
          <span id="absolute-child-1" class="absolute-child"
                onclick="void(0)">C</span>
          <span id="absolute-child-2" class="absolute-child second"
                onclick="void(0)">D</span>
        </a>
        <a id="fixed" href="#" class="zero">
          <span id="fixed-child-1" class="fixed-child"
                onclick="void(0)">E</span>
          <span id="fixed-child-2" class="fixed-child second"
                onclick="void(0)">F</span>
        </a>
        <style>
          .zero {
            display: inline-block;
            position: relative;
            width: 0;
            height: 0;
          }
          .float-child { float: left; width: 20px; height: 10px; }
          .absolute-child {
            position: absolute;
            left: 0;
            top: 20px;
            width: 20px;
            height: 10px;
          }
          .fixed-child {
            position: fixed;
            left: 0;
            top: 40px;
            width: 20px;
            height: 10px;
          }
          .second { left: 30px; }
        </style>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  auto expect_anchor_geometry_from_children =
      [this](const char* anchor_selector, const char* first_child_selector,
             const char* second_child_selector) {
        const auto* anchor_node = FindNodeBySelector(anchor_selector);
        ASSERT_TRUE(anchor_node);
        ASSERT_TRUE(anchor_node->content_attributes->geometry);
        const auto& anchor_geometry =
            *anchor_node->content_attributes->geometry;

        const auto* first_child = FindNodeBySelector(first_child_selector);
        ASSERT_TRUE(first_child);
        ASSERT_TRUE(first_child->content_attributes->geometry);
        const gfx::Rect first_child_box =
            first_child->content_attributes->geometry->visible_bounding_box;
        EXPECT_FALSE(first_child_box.IsEmpty());

        const auto* second_child = FindNodeBySelector(second_child_selector);
        ASSERT_TRUE(second_child);
        ASSERT_TRUE(second_child->content_attributes->geometry);
        const gfx::Rect second_child_box =
            second_child->content_attributes->geometry->visible_bounding_box;
        EXPECT_FALSE(second_child_box.IsEmpty());

        EXPECT_THAT(
            anchor_geometry.fragment_visible_bounding_boxes,
            testing::UnorderedElementsAre(first_child_box, second_child_box));

        gfx::Rect expected_outer_box =
            first_child->content_attributes->geometry->outer_bounding_box;
        expected_outer_box.Union(
            second_child->content_attributes->geometry->outer_bounding_box);
        EXPECT_EQ(anchor_geometry.outer_bounding_box, expected_outer_box);

        gfx::Rect expected_visible_box = first_child_box;
        expected_visible_box.Union(second_child_box);
        EXPECT_EQ(anchor_geometry.visible_bounding_box, expected_visible_box);
      };

  expect_anchor_geometry_from_children("#float", "#float-child-1",
                                       "#float-child-2");
  expect_anchor_geometry_from_children("#absolute", "#absolute-child-1",
                                       "#absolute-child-2");
  expect_anchor_geometry_from_children("#fixed", "#fixed-child-1",
                                       "#fixed-child-2");
}

TEST_F(AIPageContentAgentTest,
       ZeroAreaAncestorUsesFirstNonemptyGeometryFromEachBranch) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="anchor" href="#" class="zero">
          <span id="deep-zero-1" class="zero" onclick="void(0)">
            <span id="deep-zero-2" class="zero" onclick="void(0)">
              <span id="deep-leaf" class="deep-leaf"
                    onclick="void(0)">A</span>
            </span>
          </span>
          <span id="nonempty-branch" class="nonempty-branch"
                onclick="void(0)">
            <span id="far-leaf" class="far-leaf"
                  onclick="void(0)">B</span>
          </span>
        </a>
        <style>
          .zero {
            display: inline-block;
            position: relative;
            width: 0;
            height: 0;
          }
          .deep-leaf, .far-leaf {
            position: absolute;
            display: block;
            width: 10px;
            height: 10px;
          }
          .deep-leaf { left: 20px; top: 10px; }
          .nonempty-branch {
            display: inline-block;
            position: relative;
            width: 5px;
            height: 5px;
          }
          .far-leaf { left: 100px; top: 100px; }
        </style>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  const auto* anchor = FindNodeBySelector("#anchor");
  const auto* deep_zero_1 = FindNodeBySelector("#deep-zero-1");
  const auto* deep_zero_2 = FindNodeBySelector("#deep-zero-2");
  const auto* deep_leaf = FindNodeBySelector("#deep-leaf");
  const auto* nonempty_branch = FindNodeBySelector("#nonempty-branch");
  const auto* far_leaf = FindNodeBySelector("#far-leaf");
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(deep_zero_1);
  ASSERT_TRUE(deep_zero_2);
  ASSERT_TRUE(deep_leaf);
  ASSERT_TRUE(nonempty_branch);
  ASSERT_TRUE(far_leaf);
  ASSERT_TRUE(anchor->content_attributes->geometry);
  ASSERT_TRUE(deep_zero_1->content_attributes->geometry);
  ASSERT_TRUE(deep_zero_2->content_attributes->geometry);
  ASSERT_TRUE(deep_leaf->content_attributes->geometry);
  ASSERT_TRUE(nonempty_branch->content_attributes->geometry);
  ASSERT_TRUE(far_leaf->content_attributes->geometry);

  const auto& anchor_geometry = *anchor->content_attributes->geometry;
  const auto& deep_leaf_geometry = *deep_leaf->content_attributes->geometry;
  const auto& nonempty_branch_geometry =
      *nonempty_branch->content_attributes->geometry;
  const auto& far_leaf_geometry = *far_leaf->content_attributes->geometry;

  // Each zero-area level on the deep branch receives the same first nonempty
  // geometry from below it.
  EXPECT_EQ(deep_zero_2->content_attributes->geometry->visible_bounding_box,
            deep_leaf_geometry.visible_bounding_box);
  EXPECT_EQ(deep_zero_1->content_attributes->geometry->visible_bounding_box,
            deep_leaf_geometry.visible_bounding_box);

  // The anchor receives one contribution from each branch. The far leaf does
  // not contribute because its branch already has nonempty container geometry.
  EXPECT_THAT(anchor_geometry.fragment_visible_bounding_boxes,
              testing::UnorderedElementsAre(
                  deep_leaf_geometry.visible_bounding_box,
                  nonempty_branch_geometry.visible_bounding_box));
  EXPECT_THAT(
      anchor_geometry.fragment_visible_bounding_boxes,
      testing::Not(testing::Contains(far_leaf_geometry.visible_bounding_box)));
}

TEST_F(AIPageContentAgentTest,
       ZeroAreaAnchorsUseGeometryThroughNonpaintingWrappers) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="collapse-anchor" href="#" class="zero">
          <span style="visibility: collapse;">
            <span id="collapse-child" class="collapse-child"
                  onclick="void(0)">A</span>
          </span>
        </a>
        <a id="contents-anchor" href="#" class="zero">
          <span style="display: contents;">
            <span id="contents-child" class="contents-child"
                  onclick="void(0)">B</span>
          </span>
        </a>
        <style>
          .zero {
            display: inline-block;
            position: relative;
            width: 0;
            height: 0;
          }
          .collapse-child, .contents-child {
            position: absolute;
            display: block;
            width: 20px;
            height: 10px;
            visibility: visible;
          }
          .collapse-child { left: 10px; top: 20px; }
          .contents-child { left: 40px; top: 20px; }
        </style>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  auto expect_anchor_matches_child = [this](const char* anchor_selector,
                                            const char* child_selector) {
    const auto* anchor = FindNodeBySelector(anchor_selector);
    const auto* child = FindNodeBySelector(child_selector);
    ASSERT_TRUE(anchor);
    ASSERT_TRUE(child);
    ASSERT_TRUE(anchor->content_attributes->geometry);
    ASSERT_TRUE(child->content_attributes->geometry);

    const auto& anchor_geometry = *anchor->content_attributes->geometry;
    const auto& child_geometry = *child->content_attributes->geometry;
    EXPECT_EQ(anchor_geometry.outer_bounding_box,
              child_geometry.outer_bounding_box);
    EXPECT_EQ(anchor_geometry.visible_bounding_box,
              child_geometry.visible_bounding_box);
    EXPECT_THAT(anchor_geometry.fragment_visible_bounding_boxes,
                testing::ElementsAre(child_geometry.visible_bounding_box));
  };

  expect_anchor_matches_child("#collapse-anchor", "#collapse-child");
  expect_anchor_matches_child("#contents-anchor", "#contents-child");
}

TEST_F(AIPageContentAgentTest,
       ZeroAreaAnchorCombinesFragmentsFromMultipleSources) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0; font: 10px/10px Ahem;">
        <a id="anchor" href="#">AB CD<span id="sibling"
            onclick="void(0)">E</span></a>
        <style>
          #anchor {
            display: block;
            position: relative;
            width: 20px;
            height: 0;
          }
          #sibling {
            position: absolute;
            left: 50px;
            top: 30px;
            width: 10px;
            height: 10px;
          }
        </style>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* anchor = document->getElementById(AtomicString("anchor"));
  ASSERT_TRUE(anchor);
  Node* wrapping_text = anchor->firstChild();
  ASSERT_TRUE(wrapping_text);
  ASSERT_TRUE(wrapping_text->IsTextNode());

  const auto* anchor_node = FindNodeBySelector("#anchor");
  const auto* text_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(wrapping_text));
  const auto* sibling_node = FindNodeBySelector("#sibling");
  ASSERT_TRUE(anchor_node);
  ASSERT_TRUE(text_node);
  ASSERT_TRUE(sibling_node);
  ASSERT_TRUE(anchor_node->content_attributes->geometry);
  ASSERT_TRUE(text_node->content_attributes->geometry);
  ASSERT_TRUE(sibling_node->content_attributes->geometry);

  const auto& anchor_geometry = *anchor_node->content_attributes->geometry;
  const auto& text_geometry = *text_node->content_attributes->geometry;
  const auto& sibling_geometry = *sibling_node->content_attributes->geometry;
  ASSERT_EQ(text_geometry.fragment_visible_bounding_boxes.size(), 2u);
  ASSERT_TRUE(sibling_geometry.fragment_visible_bounding_boxes.empty());

  // `#sibling` is inside the anchor and is the wrapping text node's sibling.
  // The empty anchor therefore combines the first nonempty geometry from both
  // child branches.
  Vector<gfx::Rect> expected_fragments =
      text_geometry.fragment_visible_bounding_boxes;
  expected_fragments.push_back(sibling_geometry.visible_bounding_box);
  EXPECT_THAT(anchor_geometry.fragment_visible_bounding_boxes,
              testing::UnorderedElementsAreArray(expected_fragments));

  gfx::Rect expected_outer_box = text_geometry.outer_bounding_box;
  expected_outer_box.Union(sibling_geometry.outer_bounding_box);
  EXPECT_EQ(anchor_geometry.outer_bounding_box, expected_outer_box);

  gfx::Rect expected_visible_box = text_geometry.visible_bounding_box;
  expected_visible_box.Union(sibling_geometry.visible_bounding_box);
  EXPECT_EQ(anchor_geometry.visible_bounding_box, expected_visible_box);
}

TEST_F(AIPageContentAgentTest, InlinePreWrapGeometry) {
  // Inline wrappers that rely on white-space:pre-wrap frequently delegate all
  // actual painting to anonymous block fragments generated for line wrapping.
  // The legacy outer-bounding-box path used AbsoluteBoundingBoxRect() on the
  // LayoutInline host, so it produced an empty rect even though the wrapped
  // text occupied multiple lines. Mapping via GeometryMapper keeps outer and
  // visible boxes consistent in these inlines-with-block-descendants cases.
  ScopedAIPageContentOuterBoxMapToAncestorSpaceForTest enable_outer_box_mapping(
      true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; font: 16px/16px Ahem; }
        #prewrap-inline { white-space: pre-wrap; }
      </style>
      <body>
        <span id="prewrap-inline">
          <span>Label:</span> Wrapped inline text.
        </span>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();
  GetAIPageContentWithActionableElements();

  const auto* entry_node = FindNodeBySelector("#prewrap-inline");
  ASSERT_TRUE(entry_node);
  ASSERT_TRUE(entry_node->content_attributes);
  ASSERT_TRUE(entry_node->content_attributes->geometry);

  const auto& geometry = *entry_node->content_attributes->geometry;
  EXPECT_FALSE(geometry.outer_bounding_box.IsEmpty());
  EXPECT_FALSE(geometry.visible_bounding_box.IsEmpty());
  EXPECT_EQ(geometry.outer_bounding_box, geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest, IframeOuterBoxNotViewportClipped) {
  // Force outer-box mapping on so GeometryMapper is used for both the visible
  // and unclipped bounds.
  ScopedAIPageContentOuterBoxMapToAncestorSpaceForTest enable_outer_box_mapping(
      true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; }
        iframe {
          border: none;
          width: 200px;
          height: 150px;
        }
      </style>
      <body>
        <iframe id="offscreen-frame" srcdoc="
          <style>
            body { margin: 0; height: 800px; position: relative; font: 10px/10px Ahem; }
            #deep {
              position: absolute;
              left: 20px;
              top: -10px;
              width: 50px;
              height: 40px;
              background: lightgreen;
            }
          </style>
          <body>
            <a id='deep' href='#'>Deep target</a>
          </body>">
        </iframe>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);
  test::RunPendingTasks();
  view->UpdateAllLifecyclePhasesForTest();
  auto* iframe_element = DynamicTo<HTMLIFrameElement>(
      document->getElementById(AtomicString("offscreen-frame")));
  ASSERT_TRUE(iframe_element);
  LocalFrame* child_frame =
      DynamicTo<LocalFrame>(iframe_element->ContentFrame());
  ASSERT_TRUE(child_frame);
  PageTestBase::LoadAhem(*child_frame);
  if (LocalFrameView* child_view = child_frame->View()) {
    test::RunPendingTasks();
    child_view->UpdateAllLifecyclePhasesForTest();
  }
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);

  Element* deep = child_document->getElementById(AtomicString("deep"));
  ASSERT_TRUE(deep);

  GetAIPageContentWithActionableElements();

  DOMNodeId deep_dom_node_id = DOMNodeIds::IdForNode(deep);
  ASSERT_GE(deep_dom_node_id, 1);
  const auto* deep_node = FindNodeByDomNodeId(deep_dom_node_id);
  ASSERT_TRUE(deep_node);
  ASSERT_TRUE(deep_node->content_attributes);
  ASSERT_TRUE(deep_node->content_attributes->geometry);

  // The element straddles the iframe's viewport top edge. When
  // kSkipAncestorAndViewportClips is honored, MapToVisualRectInAncestorSpace
  // skips that viewport clip so the outer box reports the true location in the
  // embedder viewport, while the visible box remains clipped to the portion
  // that is painted.
  const auto& geometry = *deep_node->content_attributes->geometry;
  EXPECT_EQ(geometry.outer_bounding_box, gfx::Rect(20, -10, 50, 40));
  EXPECT_EQ(geometry.visible_bounding_box, gfx::Rect(20, 0, 50, 30));
}

TEST_F(AIPageContentAgentTest, InlineBlockFixedDescendantKeepsGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; font: 10px/10px Ahem; }
        .content { padding: 60px 0 0 40px; }
        a.inline-block-anchor {
          display: inline-block;
          width: 100px;
          height: 100px;
          border: 1px solid black;
        }
        .fixed-box {
          position: fixed;
          top: 0;
          left: 0;
          width: 200px;
          height: 25px;
        }
      </style>
      <body>
        <div class="content">
          <a id="anchor" class="inline-block-anchor" href="#test">
            <div class="fixed-box">a</div>
          </a>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  GetAIPageContentWithActionableElements();

  const auto* anchor_node = FindNodeBySelector("#anchor");
  ASSERT_TRUE(anchor_node);
  const auto& attributes = *anchor_node->content_attributes;
  EXPECT_EQ(attributes.attribute_type,
            mojom::blink::AIPageContentAttributeType::kAnchor);
  ASSERT_TRUE(attributes.geometry);

  const auto& geometry = *attributes.geometry;
  EXPECT_EQ(gfx::Rect(40, 60, 102, 102), geometry.outer_bounding_box);
  EXPECT_EQ(geometry.outer_bounding_box, geometry.visible_bounding_box);
}

TEST_F(AIPageContentAgentTest, GeometryIncludesCssPosition) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; font: 10px/10px Ahem; }
        #fixed {
          position: fixed;
          top: 0;
          left: 0;
          width: 50px;
          height: 10px;
        }
      </style>
      <body>
        <button id="fixed">Action</button>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  GetAIPageContentWithActionableElements();

  const auto* fixed_node = FindNodeBySelector("#fixed");
  ASSERT_TRUE(fixed_node);
  ASSERT_TRUE(fixed_node->content_attributes);
  ASSERT_TRUE(fixed_node->content_attributes->geometry);
  // A fixed control should carry its computed CSS position alongside geometry.
  EXPECT_EQ(fixed_node->content_attributes->geometry->css_position,
            mojom::blink::AIPageContentCssPosition::kFixed);
}

TEST_F(AIPageContentAgentTest, TableTextClippedByScrollerBeforeScroll) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; font: 10px/10px Ahem; }
        * { margin: 0; padding: 0; box-sizing: border-box; }
        main {
          width: 70px;
          height: 30px;
          overflow: auto;
        }
        table {
          width: 120%;
          height: 30px;
          table-layout: fixed;
          border-collapse: collapse;
        }
        td.small10x10 {
          width: 100px;
          height: 3ch;
          vertical-align: top;
          font: 10px/10px Ahem;
        }
      </style>
      <body>
        <main id="scroller">
          <table>
            <tr>
              <td id="cell" class="small10x10">ABC DEF GHI JKL MNO PQR STU VWX YZ 0123456789</td>
              <td></td>
            </tr>
            <tr>
              <td></td>
              <td style="height: 100vh; width: 100vh;"></td>
            </tr>
          </table>
        </main>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);

  Element* cell = document->getElementById(AtomicString("cell"));
  ASSERT_TRUE(cell);
  Node* text = cell->firstChild();
  ASSERT_TRUE(text);
  ASSERT_TRUE(text->IsTextNode());

  const auto* text_node = FindNodeByDomNodeId(DOMNodeIds::IdForNode(text));
  ASSERT_TRUE(text_node);
  ASSERT_TRUE(text_node->content_attributes->geometry);

  Element* scroller_element =
      document->getElementById(AtomicString("scroller"));
  ASSERT_TRUE(scroller_element);

  const auto& geometry = *text_node->content_attributes->geometry;
  const auto& fragments = geometry.fragment_visible_bounding_boxes;
  const ComputedStyle& before_style = text->GetLayoutObject()->Style();
  LocalFrame* local_frame = document->GetFrame();
  ASSERT_TRUE(local_frame);
  EXPECT_NEAR(before_style.ComputedFontSize(), 10.0f, 0.01f);
  EXPECT_NEAR(before_style.GetFont()->GetFontDescription().ComputedSize(),
              10.0f, 0.01f);

  EXPECT_EQ(gfx::Rect(0, 0, 100, 50), geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 70, 30), geometry.visible_bounding_box);
  ASSERT_EQ(fragments.size(), 3u);
  EXPECT_EQ(fragments[0], gfx::Rect(0, 0, 70, 10));
  EXPECT_EQ(fragments[1], gfx::Rect(0, 10, 70, 10));
  EXPECT_EQ(fragments[2], gfx::Rect(0, 20, 70, 10));
}

TEST_F(AIPageContentAgentTest, TableTextClippedByScrollerAfterScroll) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; font: 10px/10px Ahem; }
        * { margin: 0; padding: 0; box-sizing: border-box; }
        main {
          width: 70px;
          height: 30px;
          overflow: auto;
        }
        table {
          width: 120%;
          height: 30px;
          table-layout: fixed;
          border-collapse: collapse;
        }
        td.small10x10 {
          width: 100px;
          height: 3ch;
          vertical-align: top;
          font: 10px/10px Ahem;
        }
      </style>
      <body>
        <main id="scroller">
          <table>
            <tr>
              <td id="cell" class="small10x10">ABC DEF GHI JKL MNO PQR STU VWX YZ 0123456789</td>
              <td></td>
            </tr>
            <tr>
              <td></td>
              <td style="height: 100vh; width: 100vh;"></td>
            </tr>
          </table>
        </main>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);

  Element* scroller = document->getElementById(AtomicString("scroller"));
  ASSERT_TRUE(scroller);
  scroller->setScrollLeft(15);
  scroller->setScrollTop(15);

  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);
  test::RunPendingTasks();
  view->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  Element* cell = document->getElementById(AtomicString("cell"));
  ASSERT_TRUE(cell);
  Node* text = cell->firstChild();
  ASSERT_TRUE(text);
  ASSERT_TRUE(text->IsTextNode());

  const auto* text_node = FindNodeByDomNodeId(DOMNodeIds::IdForNode(text));
  ASSERT_TRUE(text_node);
  ASSERT_TRUE(text_node->content_attributes->geometry);

  const auto& geometry = *text_node->content_attributes->geometry;
  const auto& fragments = geometry.fragment_visible_bounding_boxes;
  const ComputedStyle& after_style = text->GetLayoutObject()->Style();
  std::string fragments_trace;
  for (wtf_size_t i = 0; i < fragments.size(); ++i) {
    if (!fragments_trace.empty()) {
      fragments_trace.append("; ");
    }
    std::string fragment_rect = fragments[i].ToString();
    fragments_trace.append(
        base::StringPrintf("%zu:%s", i, fragment_rect.c_str()));
  }
  LocalFrame* local_frame = document->GetFrame();
  ASSERT_TRUE(local_frame);
  EXPECT_NEAR(after_style.ComputedFontSize(), 10.0f, 0.01f);
  EXPECT_NEAR(after_style.GetFont()->GetFontDescription().ComputedSize(), 10.0f,
              0.01f);

  EXPECT_EQ(gfx::Rect(-15, -15, 100, 50), geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 70, 30), geometry.visible_bounding_box);
  ASSERT_EQ(fragments.size(), 4u);
  EXPECT_EQ(fragments[0], gfx::Rect(0, 0, 55, 5));
  EXPECT_EQ(fragments[1], gfx::Rect(0, 5, 55, 10));
  EXPECT_EQ(fragments[2], gfx::Rect(0, 15, 70, 10));
  EXPECT_EQ(fragments[3], gfx::Rect(0, 25, 70, 5));
}

TEST_F(AIPageContentAgentTest, IframeInlineTextClippedWhenViewportScrolled) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        body { margin: 0; height: 2000px; font: 10px/10px Ahem; }
        iframe {
          border: none;
          width: 100px;
          height: 200px;
        }
      </style>
      <body>
        <iframe id="target" srcdoc="
          <style>
            body { margin: 0; font: 10px/10px Ahem; }
            p { margin: 0; background: red; }
          </style>
          <body>
            <p id='inner'>ABC DEF GHI JKL MNO PQR STU</p>
          </body>">
        </iframe>
      </body>)HTML",
      url_test_helpers::ToKURL("http://example.com"));

  LoadAhem();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* scrolling_element = document->scrollingElement();
  ASSERT_TRUE(scrolling_element);
  scrolling_element->setScrollLeft(15);
  scrolling_element->setScrollTop(15);

  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);
  test::RunPendingTasks();
  view->UpdateAllLifecyclePhasesForTest();

  HTMLIFrameElement* iframe_element = DynamicTo<HTMLIFrameElement>(
      document->getElementById(AtomicString("target")));
  ASSERT_TRUE(iframe_element);
  LocalFrame* child_frame =
      DynamicTo<LocalFrame>(iframe_element->ContentFrame());
  ASSERT_TRUE(child_frame);
  // Load Ahem inside the iframe before we snapshot geometry to avoid races on
  // platforms where font activation is asynchronous.
  PageTestBase::LoadAhem(*child_frame);
  test::RunPendingTasks();
  if (LocalFrameView* child_view = child_frame->View()) {
    child_view->UpdateAllLifecyclePhasesForTest();
  }
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);

  Element* inner_p = child_document->getElementById(AtomicString("inner"));
  ASSERT_TRUE(inner_p);
  Node* inner_text = inner_p->firstChild();
  ASSERT_TRUE(inner_text);
  ASSERT_TRUE(inner_text->IsTextNode());

  GetAIPageContentWithActionableElements();

  const auto* text_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(inner_text));
  ASSERT_TRUE(text_node);
  ASSERT_TRUE(text_node->content_attributes->geometry);

  const auto& geometry = *text_node->content_attributes->geometry;
  const auto& fragments = geometry.fragment_visible_bounding_boxes;
  const ComputedStyle& iframe_style = inner_text->GetLayoutObject()->Style();
  std::string fragments_trace;
  for (wtf_size_t i = 0; i < fragments.size(); ++i) {
    if (!fragments_trace.empty()) {
      fragments_trace.append("; ");
    }
    std::string fragment_rect = fragments[i].ToString();
    fragments_trace.append(
        base::StringPrintf("%zu:%s", i, fragment_rect.c_str()));
  }
  EXPECT_NEAR(iframe_style.ComputedFontSize(), 10.0f, 0.01f);
  EXPECT_NEAR(iframe_style.GetFont()->GetFontDescription().ComputedSize(),
              10.0f, 0.01f);
  EXPECT_EQ(AtomicString("Ahem"),
            iframe_style.GetFont()->GetFontDescription().Family().FamilyName());

  EXPECT_EQ(gfx::Rect(0, -15, 70, 40), geometry.outer_bounding_box);
  EXPECT_EQ(gfx::Rect(0, 0, 70, 25), geometry.visible_bounding_box);
  ASSERT_EQ(fragments.size(), 3u);
  EXPECT_EQ(fragments[0], gfx::Rect(0, 0, 70, 5));
  EXPECT_EQ(fragments[1], gfx::Rect(0, 5, 70, 10));
  EXPECT_EQ(fragments[2], gfx::Rect(0, 15, 30, 10));
}

TEST_F(AIPageContentAgentTest, CSSHoverPseudoClass) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          div:hover {
            background-color: red;
          }
        </style>
        <div onclick=console.log(1)></div>
        <p>sibling</p>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  EXPECT_TRUE(
      div_node.content_attributes->node_interaction_info->clickability_reasons
          .Contains(ClickabilityReason::kHoverPseudoClass));

  const auto& p_node = *ContentRootNode().children_nodes[1];
  EXPECT_FALSE(
      p_node.content_attributes->node_interaction_info->clickability_reasons
          .Contains(ClickabilityReason::kHoverPseudoClass));
}

TEST_F(AIPageContentAgentTest, CSSHoverPseudoClassNotInherited) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), R"(
      <body>
        <style>
          div:hover {
            background-color: red;
          }
        </style>
        <div onclick=console.log(1)>
          <p>child</p>
        </div>
        <p>sibling</p>
      </body>)",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& div_node = *ContentRootNode().children_nodes[0];
  EXPECT_TRUE(
      div_node.content_attributes->node_interaction_info->clickability_reasons
          .Contains(ClickabilityReason::kHoverPseudoClass));

  const auto& child_p_node = *div_node.children_nodes[0];
  EXPECT_FALSE(child_p_node.content_attributes->node_interaction_info
                   ->clickability_reasons.Contains(
                       ClickabilityReason::kHoverPseudoClass));

  const auto& sibling_p_node = *ContentRootNode().children_nodes[1];
  EXPECT_FALSE(sibling_p_node.content_attributes->node_interaction_info
                   ->clickability_reasons.Contains(
                       ClickabilityReason::kHoverPseudoClass));
}

// Tests hit-testing and z-order computations for AIPageContentAgent.
class AIPageContentAgentTestZOrder : public AIPageContentAgentTest {};

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsBasic) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p style='background:red'>Text 1</p>"
      "  <p>Text 2</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;

  ASSERT_TRUE(root.content_attributes->node_interaction_info);
  EXPECT_EQ(
      root.content_attributes->node_interaction_info->document_scoped_z_order,
      1);

  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& html = *root.children_nodes.at(0);
  EXPECT_EQ(
      html.content_attributes->node_interaction_info->document_scoped_z_order,
      2);

  ASSERT_EQ(html.children_nodes.size(), 1u);
  const auto& body = *html.children_nodes.at(0);
  EXPECT_EQ(
      body.content_attributes->node_interaction_info->document_scoped_z_order,
      3);

  // The tree should look as follows, with the given z order.
  // root - 1
  // |_html - 2
  //    |_body - 3
  //      |_p - 4
  //      | |_Text1 - 5
  //      |_p - 6
  //        |_Text2 - 7
  ASSERT_EQ(body.children_nodes.size(), 2u);
  const auto& p1 = *body.children_nodes.at(0);
  EXPECT_EQ(
      p1.content_attributes->node_interaction_info->document_scoped_z_order, 4);

  const auto& p2 = *body.children_nodes.at(1);
  EXPECT_EQ(
      p2.content_attributes->node_interaction_info->document_scoped_z_order, 6);

  ASSERT_EQ(p1.children_nodes.size(), 1u);
  const auto& text1 = *p1.children_nodes.at(0);
  CheckTextNode(text1, "Text 1");
  EXPECT_EQ(
      text1.content_attributes->node_interaction_info->document_scoped_z_order,
      5);

  ASSERT_EQ(p2.children_nodes.size(), 1u);
  const auto& text2 = *p2.children_nodes.at(0);
  CheckTextNode(text2, "Text 2");
  EXPECT_EQ(
      text2.content_attributes->node_interaction_info->document_scoped_z_order,
      7);
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsFixedPos) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p style='position: fixed; top: 10px;'>Text 1</p>"
      "  <p>Text 2</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  // The first node is now on top.
  const auto& p1 = *root.children_nodes.at(0);
  ASSERT_TRUE(p1.content_attributes->node_interaction_info);
  ASSERT_TRUE(
      p1.content_attributes->node_interaction_info->document_scoped_z_order);
  EXPECT_EQ(
      p1.content_attributes->node_interaction_info->document_scoped_z_order, 6);

  const auto& p2 = *root.children_nodes.at(1);
  ASSERT_TRUE(p2.content_attributes->node_interaction_info);
  ASSERT_TRUE(
      p2.content_attributes->node_interaction_info->document_scoped_z_order);
  EXPECT_EQ(
      p2.content_attributes->node_interaction_info->document_scoped_z_order, 4);
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsPointerNone) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p style='pointer-events:none'>Text 1</p>"
      "  <p>Text 2</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  // The first node is not actionable and records kPointerEventsNone.
  const auto& p1 = *root.children_nodes.at(0);
  ASSERT_TRUE(p1.content_attributes->node_interaction_info);
  EXPECT_FALSE(p1.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_TRUE(p1.content_attributes->node_interaction_info->clickability_reasons
                  .empty());
  EXPECT_THAT(
      p1.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone));

  const auto& p2 = *root.children_nodes.at(1);
  ASSERT_TRUE(p2.content_attributes->node_interaction_info);
  ASSERT_TRUE(
      p2.content_attributes->node_interaction_info->document_scoped_z_order);
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsOffscreen) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p style='cursor:pointer; position:fixed; top:110vh;'>Text 1</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  // A viewport-anchored node parked offscreen cannot be reached by scrolling,
  // so APC clears its actionable metadata and marks it unreachable.
  const auto& p1 = *root.children_nodes.at(0);
  ASSERT_TRUE(p1.content_attributes->node_interaction_info);
  EXPECT_FALSE(p1.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_TRUE(p1.content_attributes->node_interaction_info->clickability_reasons
                  .empty());
  EXPECT_THAT(
      p1.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsOffscreenFeatureDisabled) {
  ScopedAIPageContentAnchoredFixedOffscreenNonActionabilityForTest
      scoped_feature(false);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p style='cursor:pointer; position:fixed; top:110vh;'>Text 1</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();
  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  // With the new gate disabled, APC keeps the previous behavior and still
  // serializes actionability for the offscreen fixed node.
  const auto& p1 = *root.children_nodes.at(0);
  ASSERT_TRUE(p1.content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsNestedScrollerOffscreenFeaturesDisabled) {
  ScopedAIPageContentAnchoredFixedOffscreenNonActionabilityForTest
      scoped_fixed_feature(false);
  ScopedAIPageContentAnchoredNonFixedOffscreenNonActionabilityForTest
      scoped_non_fixed_feature(false);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <p id="target" style="cursor: pointer; position: absolute; left: -9999px; top: 100px;">Text 1</p>
          <div style="height: 1000px;"></div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // Overflow-container state is tracked during traversal even when the
  // actionability gates are off. With both gates disabled, APC should keep the
  // older behavior and leave this offscreen nested-scroller target actionable.
  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsFixedScrollableAncestorKeepsOffscreenChildActionable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0;'>"
      "  <div id='dialog' style='position: fixed; inset: 0;'>"
      "    <div id='scroller' style='height: 100px; overflow-y: auto;'>"
      "      <div style='height: 1200px;'></div>"
      "      <button id='target'>Bottom action</button>"
      "    </div>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // The button is below the current scrollport inside the fixed dialog, but it
  // is still reachable by scrolling #scroller. APC should keep it actionable so
  // downstream clients can scroll the ancestor before clicking the button.
  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsFixedScrollerEscapesUnreachableAncestorScroller) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0;'>"
      "  <div id='outer-scroller' style='overflow: auto; width: 200px;"
      "      height: 200px; position: absolute; left: -9999px; top: 0;'>"
      "    <div id='fixed-scroller' style='position: fixed; overflow: auto;"
      "        width: 100px; height: 100px; left: 10px; top: 10px;'>"
      "      <p id='target' style='cursor: pointer;'>Text 1</p>"
      "      <div style='height: 200px;'></div>"
      "    </div>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // The fixed scroller escapes the offscreen ancestor scroller and is visible
  // in the viewport. Its target should not inherit the ancestor's unreachable
  // overflow state.
  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsOffscreenFixedInsideTransform) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0; height: 2500px;'>"
      "  <div style='height: 1200px;'></div>"
      "  <div style='transform: translateZ(0); position: relative;'>"
      "    <p id='target' style='cursor:pointer; position:fixed; top:0;'>"
      "      Text 1"
      "    </p>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsAbsoluteNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='target' style='cursor:pointer; position:absolute;"
      "      left:-9999px; top:0;'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsAbsoluteReachableByScroll) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0; height: 7000px;'>"
      "  <p id='target' style='cursor:pointer; position:absolute;"
      "      left:0; top:5000px;'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsAbsoluteReachableWhenScrolledPast) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin: 0; height: 7000px;'>"
      "  <p id='target' style='cursor:pointer; position:absolute;"
      "      left:0; top:200px;'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Scroll the page so the target moves above the current viewport. The node
  // should still stay actionable because the user can scroll back to it.
  helper_.LocalMainFrame()->ExecuteScript(
      WebScriptSource("window.scrollTo(0, 2000);"));
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  ASSERT_TRUE(document->View());
  document->View()->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsAbsoluteReachableWhenScrolledPastOnHighDPI) {
  // This regression combines the two coordinate transforms the offscreen check
  // now relies on: a visual-viewport shift from browser controls and a scaled
  // page surface. The node is above the current viewport, but it should remain
  // actionable because the user can scroll back to it.
  frame_test_helpers::WebViewHelper high_dpi_helper(base::BindRepeating(
      [](base::PassKey<WebLocalFrame> pass_key,
         CrossVariantMojoAssociatedRemote<
             mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
         CrossVariantMojoAssociatedReceiver<
             mojom::blink::FrameWidgetInterfaceBase> frame_widget,
         CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
             widget_host,
         CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
             widget,
         scoped_refptr<base::SingleThreadTaskRunner> task_runner,
         const viz::FrameSinkId& frame_sink_id, bool hidden,
         bool never_composited, bool is_for_child_local_root,
         bool is_for_nested_main_frame,
         bool is_for_scalable_page) -> frame_test_helpers::TestWebFrameWidget* {
        auto* test_web_frame_widget =
            MakeGarbageCollected<frame_test_helpers::TestWebFrameWidget>(
                std::move(pass_key), std::move(frame_widget_host),
                std::move(frame_widget), std::move(widget_host),
                std::move(widget), std::move(task_runner), frame_sink_id,
                hidden, never_composited, is_for_child_local_root,
                is_for_nested_main_frame, is_for_scalable_page);
        display::ScreenInfo screen_info;
        screen_info.device_scale_factor = 2.f;
        test_web_frame_widget->SetInitialScreenInfo(screen_info);
        return test_web_frame_widget;
      }));
  high_dpi_helper.InitializeWithSettings(
      [](WebSettings* settings) { settings->SetTextAreasAreResizable(true); });
  high_dpi_helper.LoadAhem();
  ASSERT_TRUE(high_dpi_helper.LocalMainFrame());

  constexpr gfx::Size kDipViewportSize{464, 828};
  constexpr int kDeviceScaleFactor = 2;
  high_dpi_helper.Resize(
      gfx::Size(kDipViewportSize.width() * kDeviceScaleFactor,
                kDipViewportSize.height() * kDeviceScaleFactor));

  frame_test_helpers::LoadHTMLString(
      high_dpi_helper.LocalMainFrame(),
      "<body style='margin: 0; height: 7000px;'>"
      "  <p id='target' style='cursor:pointer; position:absolute;"
      "      left:0; top:200px;'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document =
      high_dpi_helper.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);

  // Establish layout before applying viewport transforms.
  view->UpdateAllLifecyclePhasesForTest();

  constexpr int kVisualViewportOffsetDip = 20;
  document->GetPage()->GetChromeClient().SetBrowserControlsState(
      kVisualViewportOffsetDip, 0, /*shrinks_layout=*/true);

  ScriptState* script_state =
      ToScriptStateForMainWorld(high_dpi_helper.LocalMainFrame()->GetFrame());
  ScriptState::Scope scope(script_state);
  ViewTransitionSupplement::startViewTransition(script_state, *document,
                                                IGNORE_EXCEPTION_FOR_TESTING);
  test::RunPendingTasks();

  high_dpi_helper.LocalMainFrame()->ExecuteScript(
      WebScriptSource("window.scrollTo(0, 2000);"));
  view->UpdateAllLifecyclePhasesForTest();

  Element* target_element = document->getElementById(AtomicString("target"));
  ASSERT_TRUE(target_element);
  const DOMNodeId target_dom_node_id = DOMNodeIds::IdForNode(target_element);
  ASSERT_GT(target_dom_node_id, kInvalidDOMNodeId);

  auto options = GetAIPageContentOptionsForTest();
  options->mode = mojom::blink::AIPageContentMode::kActionableElements;
  auto* agent = AIPageContentAgent::GetOrCreateForTesting(*document);
  ASSERT_TRUE(agent);
  auto content = agent->GetAIPageContentInternal(*options);
  ASSERT_TRUE(content);
  ASSERT_TRUE(content->root_node);

  const auto* target_node =
      FindNodeByDomNodeId(*content->root_node, target_dom_node_id);
  ASSERT_TRUE(target_node);
  ASSERT_TRUE(target_node->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target_node->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsNestedScrollerAbsoluteReachable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; position: absolute; left: 0; top: 1500px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* scroller = document->getElementById(AtomicString("scroller"));
  ASSERT_TRUE(scroller);
  scroller->setScrollTop(1000);

  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);
  test::RunPendingTasks();
  view->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsNestedScrollerAbsoluteReachableWhenScrolledPast) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; position: absolute; left: 0; top: 200px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  Element* scroller = document->getElementById(AtomicString("scroller"));
  ASSERT_TRUE(scroller);
  // The target is above the scroller's current viewport, but the user can
  // scroll the container back to it.
  scroller->setScrollTop(1000);

  LocalFrameView* view = document->View();
  ASSERT_TRUE(view);
  test::RunPendingTasks();
  view->UpdateAllLifecyclePhasesForTest();

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsFixedNestedScrollerAbsoluteReachable) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: fixed; left: 0; top: 0;">
          <div style="height: 2000px; position: relative;">
            <p id="target" style="cursor: pointer; position: absolute; left: 0; top: 1500px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  // The fixed container is visible, so the user can scroll it to the target.
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsFixedChildOfScrollerNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; position: fixed; left: 0; top: 1500px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  // The target is fixed to the viewport, so scrolling its DOM scroller cannot
  // bring it into view.
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsNestedScrollerAbsoluteNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; position: absolute; left: -9999px; top: 100px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsOverflowHiddenAbsoluteNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="clipper" style="overflow: hidden; width: 200px; height: 200px; position: relative;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; position: absolute; left: 0; top: 1500px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  // `overflow: hidden` clips the target, but the user cannot scroll the
  // clipper.
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsOffscreenScrollerSelfNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="cursor: pointer; overflow: auto; width: 200px; height: 200px; position: absolute; left: -9999px; top: 0;">
          <div style="height: 2000px;">Text 1</div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* scroller = FindNodeBySelector("#scroller");
  ASSERT_TRUE(scroller);
  // A scroller must be reachable through its parent before it can be
  // actionable.
  ASSERT_TRUE(scroller->content_attributes->node_interaction_info);
  EXPECT_TRUE(scroller->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(
      scroller->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(scroller->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      scroller->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsOffscreenNestedScrollerAbsoluteNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: absolute; left: -9999px; top: 0;">
          <div style="height: 2000px; position: relative;">
            <p id="target" style="cursor: pointer; position: absolute; left: 0; top: 100px;">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  // A child cannot be reached when its nearest scroller is itself offscreen.
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsOffscreenScrollerIframeChildNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px; position: absolute; left: -9999px; top: 0;">
          <iframe id="target-frame"
                  src="about:blank"
                  style="border: 0; width: 200px; height: 200px;"></iframe>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  auto* iframe_element = DynamicTo<HTMLIFrameElement>(
      document->getElementById(AtomicString("target-frame")));
  ASSERT_TRUE(iframe_element);
  auto* child_frame = DynamicTo<LocalFrame>(iframe_element->ContentFrame());
  ASSERT_TRUE(child_frame);
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);
  ASSERT_TRUE(child_document->body());

  child_document->body()->SetInnerHTMLWithoutTrustedTypes(
      "<body style='margin: 0;'>"
      "  <button id='target'>Text 1</button>"
      "</body>");

  LocalFrameView* child_view = child_document->View();
  ASSERT_TRUE(child_view);
  test::RunPendingTasks();
  child_view->UpdateAllLifecyclePhasesForTest();

  Element* target_element =
      child_document->getElementById(AtomicString("target"));
  ASSERT_TRUE(target_element);
  const DOMNodeId target_dom_node_id = DOMNodeIds::IdForNode(target_element);
  ASSERT_GT(target_dom_node_id, kInvalidDOMNodeId);

  GetAIPageContentWithActionableElements();

  const auto* target_node = FindNodeByDomNodeId(target_dom_node_id);
  ASSERT_TRUE(target_node);
  // The iframe is inside an unreachable scroller, so its child cannot be
  // directly actionable in this APC snapshot.
  ASSERT_TRUE(target_node->content_attributes->node_interaction_info);
  EXPECT_TRUE(target_node->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(
      target_node->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target_node->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target_node->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsStaticNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='target' style='cursor:pointer; transform: translate(-9999px, "
      "-9999px);'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsNestedScrollerStaticNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <div id="scroller" style="overflow: auto; width: 200px; height: 200px;">
          <div style="height: 2000px;">
            <p id="target" style="cursor: pointer; transform: translate(-9999px, -9999px);">Text 1</p>
          </div>
        </div>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsRelativeNegativeTrap) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='target' style='cursor:pointer; position:relative; "
      "left:-9999px; top:0;'>"
      "    Text 1"
      "  </p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* target = FindNodeBySelector("#target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->content_attributes->node_interaction_info);
  EXPECT_TRUE(target->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(target->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(target->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      target->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder,
       HitTestElementsIFrameAbsoluteReachableWhenScrolledPast) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <iframe id="target-frame"
                src="about:blank"
                style="border: 0; width: 200px; height: 200px;"></iframe>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  auto* iframe_element = DynamicTo<HTMLIFrameElement>(
      document->getElementById(AtomicString("target-frame")));
  ASSERT_TRUE(iframe_element);
  auto* child_frame = DynamicTo<LocalFrame>(iframe_element->ContentFrame());
  ASSERT_TRUE(child_frame);
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);
  ASSERT_TRUE(child_document->body());

  child_document->body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>"
      "  body { margin: 0; height: 7000px; }"
      "  #target { cursor: pointer; position: absolute; left: 0; top: 200px; }"
      "</style>"
      "<p id='target'>Text 1</p>");

  // Scroll the iframe document so the target moves above the iframe viewport.
  // The node should stay actionable because the iframe can scroll back to it.
  Element* child_scrolling_element = child_document->scrollingElement();
  ASSERT_TRUE(child_scrolling_element);
  child_scrolling_element->setScrollTop(2000);

  LocalFrameView* child_view = child_document->View();
  ASSERT_TRUE(child_view);
  test::RunPendingTasks();
  child_view->UpdateAllLifecyclePhasesForTest();

  Element* target_element =
      child_document->getElementById(AtomicString("target"));
  ASSERT_TRUE(target_element);
  const DOMNodeId target_dom_node_id = DOMNodeIds::IdForNode(target_element);
  ASSERT_GT(target_dom_node_id, kInvalidDOMNodeId);

  GetAIPageContentWithActionableElements();

  const auto* target_node = FindNodeByDomNodeId(target_dom_node_id);
  ASSERT_TRUE(target_node);
  ASSERT_TRUE(target_node->content_attributes->node_interaction_info);

  const auto& interaction_info =
      *target_node->content_attributes->node_interaction_info;
  EXPECT_FALSE(interaction_info.clickability_reasons.empty());
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsIFrameFixedOffscreen) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body style="margin: 0;">
        <iframe id="target-frame"
                src="about:blank"
                style="border: 0; width: 200px; height: 200px;"></iframe>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  auto* iframe_element = DynamicTo<HTMLIFrameElement>(
      document->getElementById(AtomicString("target-frame")));
  ASSERT_TRUE(iframe_element);
  auto* child_frame = DynamicTo<LocalFrame>(iframe_element->ContentFrame());
  ASSERT_TRUE(child_frame);
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);
  ASSERT_TRUE(child_document->body());

  child_document->body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>"
      "  body { margin: 0; min-height: 400px; }"
      "  #sheet {"
      "    position: fixed;"
      "    left: 0;"
      "    right: 0;"
      "    bottom: 0;"
      "    transform: translateY(100%);"
      "  }"
      "</style>"
      "<button id='trigger'>Open sizes</button>"
      "<div id='sheet'><button id='item'>Size 6.5</button></div>");

  LocalFrameView* child_view = child_document->View();
  ASSERT_TRUE(child_view);
  test::RunPendingTasks();
  child_view->UpdateAllLifecyclePhasesForTest();

  Element* trigger_element =
      child_document->getElementById(AtomicString("trigger"));
  ASSERT_TRUE(trigger_element);
  const DOMNodeId trigger_dom_node_id = DOMNodeIds::IdForNode(trigger_element);
  ASSERT_GT(trigger_dom_node_id, kInvalidDOMNodeId);

  Element* item_element = child_document->getElementById(AtomicString("item"));
  ASSERT_TRUE(item_element);
  const DOMNodeId item_dom_node_id = DOMNodeIds::IdForNode(item_element);
  ASSERT_GT(item_dom_node_id, kInvalidDOMNodeId);

  GetAIPageContentWithActionableElements();

  const auto* trigger_node = FindNodeByDomNodeId(trigger_dom_node_id);
  ASSERT_TRUE(trigger_node);
  ASSERT_TRUE(trigger_node->content_attributes->node_interaction_info);

  const auto* item_node = FindNodeByDomNodeId(item_dom_node_id);
  ASSERT_TRUE(item_node);
  ASSERT_TRUE(item_node->content_attributes->node_interaction_info);
  EXPECT_TRUE(item_node->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(
      item_node->content_attributes->node_interaction_info->is_focusable);
  EXPECT_FALSE(item_node->content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_THAT(
      item_node->content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsIframe) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <iframe srcdoc='<p>Text 1</p>'></iframe>
        <p>Text 2</p>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  // The iframe and outer p have z order relative to each other.
  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 2u);

  const auto& iframe = *root.children_nodes.at(0);
  ASSERT_TRUE(iframe.content_attributes->node_interaction_info);
  ASSERT_TRUE(iframe.content_attributes->node_interaction_info
                  ->document_scoped_z_order);

  const auto& p = *root.children_nodes.at(1);
  ASSERT_TRUE(p.content_attributes->node_interaction_info);
  ASSERT_TRUE(
      p.content_attributes->node_interaction_info->document_scoped_z_order);

  // If we're respecting tree-order traversal when computing z-order, the
  // iframe will have a lower z-order because it is the first child.
  EXPECT_LT(
      *iframe.content_attributes->node_interaction_info
           ->document_scoped_z_order,
      *p.content_attributes->node_interaction_info->document_scoped_z_order);

  ASSERT_EQ(iframe.children_nodes.size(), 1u);
  const auto& doc_inside_iframe = *iframe.children_nodes.at(0);
  ASSERT_TRUE(doc_inside_iframe.content_attributes->node_interaction_info);
  ASSERT_TRUE(doc_inside_iframe.content_attributes->node_interaction_info
                  ->document_scoped_z_order);
  EXPECT_EQ(*doc_inside_iframe.content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            1);
}

TEST_F(AIPageContentAgentTestZOrder, OverflowHiddenGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div style='width: 100px; height: 100px; overflow-y: hidden;'>"
      "     <article style='width: 50px; height: 300px;'></article>"
      "   </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& outer = ContentRootNode().children_nodes[0];
  const auto& article = outer->children_nodes[0];
  CheckAnnotatedRole(*article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);

  EXPECT_GT(*article->content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *outer->content_attributes->node_interaction_info
                 ->document_scoped_z_order);

  CheckGeometry(*outer, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
  CheckGeometry(*article, gfx::Rect(8, 8, 50, 300), gfx::Rect(8, 8, 50, 100));
}

TEST_F(AIPageContentAgentTestZOrder, OverflowVisibleGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; overflow-y: visible;'>"
      "    <article style='width: 50px; height: 300px;'></article>"
      "  </section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& outer = ContentRootNode().children_nodes[0];
  const auto& article = outer->children_nodes[0];
  CheckAnnotatedRole(*article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);

  EXPECT_GT(*article->content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *outer->content_attributes->node_interaction_info
                 ->document_scoped_z_order);

  CheckGeometry(*outer, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
  CheckGeometry(*article, gfx::Rect(8, 8, 50, 300), gfx::Rect(8, 8, 50, 300));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsRelativePos) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <section style='width: 100px; height: 100px; position: relative; "
      "overflow: clip;'>"
      "    <article style='width: 50px; height: 50px; position: absolute; "
      "left: "
      "150px; top:0px;'></article>"
      "  </section>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& outer = ContentRootNode().children_nodes[0];
  const auto& article = outer->children_nodes[0];
  CheckAnnotatedRole(*article,
                     mojom::blink::AIPageContentAnnotatedRole::kArticle);

  EXPECT_GT(*article->content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *outer->content_attributes->node_interaction_info
                 ->document_scoped_z_order);

  CheckGeometry(*outer, gfx::Rect(8, 8, 100, 100), gfx::Rect(8, 8, 100, 100));
  CheckGeometry(*article, gfx::Rect(158, 8, 50, 50), gfx::Rect());
}

TEST_F(AIPageContentAgentTestZOrder, LabelWithText) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body style='margin:0; font:1px/1px Ahem'>"
      "  <label>xyz</label>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  LoadAhem();

  GetAIPageContentWithActionableElements();

  const auto& body = ContentRootNode();
  ASSERT_EQ(body.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kContainer);
  const auto& label = *body.children_nodes.at(0);
  ASSERT_EQ(label.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kLabel);
  const auto& text = *label.children_nodes.at(0);
  ASSERT_EQ(text.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);

  SCOPED_TRACE("Label");
  CheckGeometry(label, gfx::Rect(0, 0, 3, 1), gfx::Rect(0, 0, 3, 1));
  SCOPED_TRACE("Text");
  CheckGeometry(text, gfx::Rect(0, 0, 3, 1), gfx::Rect(0, 0, 3, 1));
}

TEST_F(AIPageContentAgentTestZOrder, HitTestElementsAnchorWithSpanParent) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <span id="target-span">
          <a id="link" href="https://example.com">
            <span id="inner-span">
              This is the inner span.
             </span>
            <div id="inner-div">
              This is the inner div.
            </div>
          </a>
        </span>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  EXPECT_EQ(
      root.content_attributes->node_interaction_info->document_scoped_z_order,
      1);
  ASSERT_EQ(root.children_nodes.size(), 1u);

  const auto& html = *root.children_nodes.at(0);
  EXPECT_EQ(
      html.content_attributes->node_interaction_info->document_scoped_z_order,
      2);
  ASSERT_EQ(html.children_nodes.size(), 1u);

  const auto& body = *html.children_nodes.at(0);
  EXPECT_EQ(
      body.content_attributes->node_interaction_info->document_scoped_z_order,
      3);
  ASSERT_EQ(body.children_nodes.size(), 1u);

  // The resulting tree with corresponding z-order is:
  // root - 1
  // |_html - 2
  //    |_body - 3
  //      |_span - 4
  //        |_a - 5
  //          |_span - 6
  //          | |_text - 7
  //          |_div - 8
  //            |_text - 9

  const auto& target_span = *body.children_nodes.at(0);
  EXPECT_EQ(target_span.content_attributes->node_interaction_info
                ->document_scoped_z_order,
            4);
  ASSERT_EQ(target_span.children_nodes.size(), 1u);

  const auto& anchor = *target_span.children_nodes.at(0);
  EXPECT_EQ(
      anchor.content_attributes->node_interaction_info->document_scoped_z_order,
      5);
  ASSERT_EQ(anchor.children_nodes.size(), 2u);

  const auto& inner_span = *anchor.children_nodes.at(0);
  EXPECT_EQ(inner_span.content_attributes->node_interaction_info
                ->document_scoped_z_order,
            6);
  ASSERT_EQ(inner_span.children_nodes.size(), 1u);

  const auto& span_text = *inner_span.children_nodes.at(0);
  EXPECT_EQ(span_text.content_attributes->node_interaction_info
                ->document_scoped_z_order,
            7);

  const auto& inner_div = *anchor.children_nodes.at(1);
  EXPECT_EQ(inner_div.content_attributes->node_interaction_info
                ->document_scoped_z_order,
            8);
  ASSERT_EQ(inner_div.children_nodes.size(), 1u);

  const auto& div_text = *inner_div.children_nodes.at(0);
  EXPECT_EQ(div_text.content_attributes->node_interaction_info
                ->document_scoped_z_order,
            9);
}

TEST_F(AIPageContentAgentTestZOrder, CulledInlineWithSelfPaintingChild) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        .rel { position: relative; }
      </style>
      <body>
        <span id="btn" role="button" tabindex="0" aria-label="Button" style="cursor:pointer">
          <span class="rel">
            <svg width="14" height="14" viewBox="0 0 24 24">
              <path d="M11 17h2v-6h-2v6zm1-15C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 18c-4.41 0-8-3.59-8-8s3.59-8 8-8 8 3.59 8 8-3.59 8-8 8zM11 9h2V7h-2v2z"></path>
            </svg>
          </span>
        </span>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& html = *root.children_nodes.at(0);
  ASSERT_EQ(html.children_nodes.size(), 1u);
  const auto& body = *html.children_nodes.at(0);
  ASSERT_EQ(body.children_nodes.size(), 1u);

  // The culled inline button must receive a document_scoped_z_order lower than
  // its self-painting child, matching paint order.
  const auto& btn = *body.children_nodes.at(0);
  ASSERT_TRUE(btn.content_attributes->node_interaction_info);
  ASSERT_TRUE(btn.content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());

  const auto& inner_span = *btn.children_nodes.at(0);
  ASSERT_TRUE(inner_span.content_attributes->node_interaction_info);
  ASSERT_TRUE(inner_span.content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());

  EXPECT_LT(
      *btn.content_attributes->node_interaction_info->document_scoped_z_order,
      *inner_span.content_attributes->node_interaction_info
           ->document_scoped_z_order);
}

TEST_F(AIPageContentAgentTestZOrder, CulledInlineThroughDisplayContents) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <a href="https://example.com">
          <span style="display: contents">
            <span style="position: relative">Link</span>
          </span>
        </a>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& html = *root.children_nodes.at(0);
  ASSERT_EQ(html.children_nodes.size(), 1u);
  const auto& body = *html.children_nodes.at(0);
  ASSERT_EQ(body.children_nodes.size(), 1u);

  // The display: contents span has no layout object, so the anchor must be
  // found through the layout tree rather than the DOM.
  const auto& anchor = *body.children_nodes.at(0);
  ASSERT_TRUE(anchor.content_attributes->node_interaction_info);
  ASSERT_TRUE(anchor.content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());

  const auto& inner_span = *anchor.children_nodes.at(0);
  ASSERT_TRUE(inner_span.content_attributes->node_interaction_info);
  EXPECT_LT(*anchor.content_attributes->node_interaction_info
                 ->document_scoped_z_order,
            *inner_span.content_attributes->node_interaction_info
                 ->document_scoped_z_order);
}

TEST_F(AIPageContentAgentTestZOrder, CulledInlinePointerEventsNone) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <a href="https://example.com" style="pointer-events: none">
          <span style="position: relative; pointer-events: auto">Link</span>
        </a>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& html = *root.children_nodes.at(0);
  ASSERT_EQ(html.children_nodes.size(), 1u);
  const auto& body = *html.children_nodes.at(0);
  ASSERT_EQ(body.children_nodes.size(), 1u);

  // The anchor has pointer-events: none, so it must not receive z-order
  // or clickability reasons even though its child is hit-testable, but
  // records kPointerEventsNone.
  const auto& anchor = *body.children_nodes.at(0);
  ASSERT_TRUE(anchor.content_attributes->node_interaction_info);
  EXPECT_FALSE(anchor.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());
  EXPECT_TRUE(anchor.content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_THAT(
      anchor.content_attributes->node_interaction_info
          ->interaction_disabled_reasons,
      testing::ElementsAre(InteractionDisabledReason::kPointerEventsNone));

  const auto& inner_span = *anchor.children_nodes.at(0);
  ASSERT_TRUE(inner_span.content_attributes->node_interaction_info);
  EXPECT_TRUE(inner_span.content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());
}

TEST_F(AIPageContentAgentTestZOrder, CulledInlineVisibilityHidden) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <a href="https://example.com" style="visibility: hidden">
          <span style="position: relative; visibility: visible">Link</span>
        </a>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = *Content()->root_node;
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& html = *root.children_nodes.at(0);
  ASSERT_EQ(html.children_nodes.size(), 1u);
  const auto& body = *html.children_nodes.at(0);
  ASSERT_EQ(body.children_nodes.size(), 1u);

  // The anchor has visibility: hidden, so it must not receive z-order.
  const auto& anchor = *body.children_nodes.at(0);
  ASSERT_TRUE(anchor.content_attributes->node_interaction_info);
  EXPECT_FALSE(anchor.content_attributes->node_interaction_info
                   ->document_scoped_z_order.has_value());

  const auto& inner_span = *anchor.children_nodes.at(0);
  ASSERT_TRUE(inner_span.content_attributes->node_interaction_info);
  EXPECT_TRUE(inner_span.content_attributes->node_interaction_info
                  ->document_scoped_z_order.has_value());
}

TEST_F(AIPageContentAgentTest, LinkWithOverflowGeometry) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <style>"
      "    a {"
      "      display: inline-block;"
      "      width: 20px;"
      "      height: 20px;"
      "      overflow: visible;"
      "    }"
      "  </style>"
      "  <a href='#' style='font-size: 50px'>Text that will overflow</a>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 1u);

  auto& anchor_node = *root.children_nodes[0];
  CheckAnchorNode(anchor_node, url_test_helpers::ToKURL("http://foobar.com/#"),
                  {});

  const auto& geometry = *anchor_node.content_attributes->geometry;
  // Visible overflow is not currently included in the outer_bounding_box or
  // visible_bounding_box. This may not be the correct choice given that visible
  // overflow is hit testable. However, this is not a major concern because
  // events bubble up. If we see a problem case caused by the lack of overflow
  // inclusion we can attempt to incorporate hit test rects (which was attempted
  // previously but was non-trivial).
  EXPECT_EQ(geometry.outer_bounding_box.width(), 20);
  EXPECT_EQ(geometry.outer_bounding_box.width(), 20);
  EXPECT_EQ(geometry.visible_bounding_box.width(), 20);
  EXPECT_EQ(geometry.visible_bounding_box.height(), 20);
}

TEST_F(AIPageContentAgentTest, CursorNotAllowedButton) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
         <button style="cursor: not-allowed;">Text</button>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& button = *root.children_nodes.at(0);
  CheckHitTestableAndInteractive(button,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kHoverPseudoClass});
  EXPECT_FALSE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(button.content_attributes->node_interaction_info
                  ->interaction_disabled_reasons,
              testing::UnorderedElementsAre(
                  InteractionDisabledReason::kCursorNotAllowed));
}

TEST_F(AIPageContentAgentTest, MultipleInteractionDisabledReasons) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
         <button disabled aria-disabled=true style="cursor: not-allowed;">
           Text
         </button>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& button = *root.children_nodes.at(0);
  CheckHitTestableButNotInteractive(button);
  EXPECT_TRUE(button.content_attributes->node_interaction_info->is_disabled);
  EXPECT_THAT(button.content_attributes->node_interaction_info
                  ->interaction_disabled_reasons,
              testing::UnorderedElementsAre(
                  InteractionDisabledReason::kDisabled,
                  InteractionDisabledReason::kAriaDisabled,
                  InteractionDisabledReason::kCursorNotAllowed));
}

TEST_F(AIPageContentAgentTest, ZeroSizeActionableElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='zero' style='width: 0; height: 0;' onclick='void(0)'></div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* zero_node = FindNodeBySelector("#zero");
  // An actionable element with 0 size should still be included in the APC tree
  // if it is visible, e.g. it doesn't have visibility: hidden.
  ASSERT_TRUE(zero_node);
  ASSERT_TRUE(zero_node->content_attributes->geometry);
  EXPECT_TRUE(
      zero_node->content_attributes->geometry->outer_bounding_box.IsEmpty());
  EXPECT_TRUE(
      zero_node->content_attributes->geometry->visible_bounding_box.IsEmpty());
}

TEST_F(AIPageContentAgentTest, ZeroSizeNonActionableElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='zero' style='width: 0; height: 0;'></div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* zero_node = FindNodeBySelector("#zero");
  // A non-actionable element with 0 size should be excluded from the APC tree.
  EXPECT_FALSE(zero_node);
}

TEST_F(AIPageContentAgentTest, ZeroSizeContainerWithVisibleChild) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='zero' style='width: 0; height: 0; position: fixed;'>"
      "    <div id='visible' style='width: 10px; height: 10px;'>text</div>"
      "  </div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* zero_node = FindNodeBySelector("#zero");
  // A container with 0 size but visible children should be included.
  ASSERT_TRUE(zero_node);
  const auto* visible_node = FindNodeBySelector("#visible");
  ASSERT_TRUE(visible_node);

  // Verify that 'visible' is a child of 'zero' in the APC tree.
  bool found = false;
  for (const auto& child : zero_node->children_nodes) {
    if (child->content_attributes->dom_node_id ==
        visible_node->content_attributes->dom_node_id) {
      found = true;
      break;
    }
  }
  EXPECT_TRUE(found);
}

TEST_F(AIPageContentAgentTest, GetImageBytes) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img alt=testimg></img>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementsByTagName(AtomicString("img"))
      ->item(0)
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

  test::RunPendingTasks();

  GetAIPageContentWithActionableElements();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);

  auto& image_node = *root.children_nodes[0];
  CheckImageNode(image_node, "testimg", KURL());
  ASSERT_TRUE(image_node.content_attributes->dom_node_id.has_value());
  int32_t dom_node_id = image_node.content_attributes->dom_node_id.value();

  auto* agent = AIPageContentAgent::From(document);
  ASSERT_TRUE(agent);

  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  agent->GetImageBytes(
      dom_node_id, document.Token(),
      base::BindLambdaForTesting(
          [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
            ASSERT_TRUE(result);
            EXPECT_GT(result->image_bytes.size(), 0u);
            EXPECT_EQ(result->image_info->mime_type, "image/jpeg");
            ASSERT_TRUE(result->image_info);
            EXPECT_EQ(result->image_info->image_caption, "testimg");
            run_loop.Quit();
          }));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.AIPageContent.GetImageBytes.Status", 0 /* kSuccess */,
      1);
}

TEST_F(AIPageContentAgentTest, GetSVGImageBytesCaption) {
  ScopedAIPageContentIncludeSVGSubtreeForTest include_svg_subtree(true);
  String html(
      "<svg><image id='target' width='20' height='20' href='IMAGE'>"
      "<title>SVG image</title></image></svg>");
  html.Replace("IMAGE", kSmallImage);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), html.Utf8(),
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  const DOMNodeId target_id = GetDomNodeIdForSelector("#target");

  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(
        enabled);
    const String expected_caption = enabled ? String("SVG image") : String();
    for (bool actionable : {false, true}) {
      SCOPED_TRACE(actionable);
      auto options = GetAIPageContentOptionsForTest();
      if (actionable) {
        options->mode = mojom::blink::AIPageContentMode::kActionableElements;
      }
      GetAIPageContent(std::move(options));
      const auto* node = FindNodeByDomNodeId(target_id);
      ASSERT_TRUE(node);
      ASSERT_TRUE(node->content_attributes->image_info);
      EXPECT_EQ(node->content_attributes->image_info->image_caption,
                expected_caption);

      auto* agent = AIPageContentAgent::From(document);
      ASSERT_TRUE(agent);
      base::RunLoop run_loop;
      agent->GetImageBytes(
          target_id, document.Token(),
          base::BindLambdaForTesting(
              [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
                EXPECT_TRUE(result);
                if (result) {
                  EXPECT_GT(result->image_bytes.size(), 0u);
                  EXPECT_TRUE(result->image_info);
                  if (result->image_info) {
                    EXPECT_EQ(result->image_info->image_caption,
                              expected_caption);
                  }
                }
                run_loop.Quit();
              }));
      run_loop.Run();
    }
  }
}

TEST_F(AIPageContentAgentTest, GetImageBytesFailures) {
  base::HistogramTester histogram_tester;
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img id='img' alt='testimg'></img>"
      "  <div id='not-image'>hello</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  document.getElementById(AtomicString("img"))
      ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

  test::RunPendingTasks();

  auto* agent = AIPageContentAgent::GetOrCreateForTesting(document);
  ASSERT_TRUE(agent);

  int32_t image_node_id =
      DOMNodeIds::IdForNode(document.getElementById(AtomicString("img")));
  int32_t div_node_id =
      DOMNodeIds::IdForNode(document.getElementById(AtomicString("not-image")));

  // 1. Invalid Node ID
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        image_node_id + 9999, document.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.AIPageContent.GetImageBytes.Status",
        1 /* kNodeNotFound */, 1);
  }

  // 2. Cross-Tree Query (different LocalFrameRoot / different WebView)
  {
    frame_test_helpers::WebViewHelper helper2;
    helper2.Initialize();
    frame_test_helpers::LoadHTMLString(
        helper2.LocalMainFrame(),
        "<body>"
        "  <img id='img2' alt='testimg2'></img>"
        "</body>",
        url_test_helpers::ToKURL("http://foobar2.com"));
    auto& document2 = *helper2.LocalMainFrame()->GetFrame()->GetDocument();
    document2.getElementById(AtomicString("img2"))
        ->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

    test::RunPendingTasks();

    int32_t helper2_image_node_id =
        DOMNodeIds::IdForNode(document2.getElementById(AtomicString("img2")));

    base::RunLoop run_loop;
    agent->GetImageBytes(
        helper2_image_node_id, document2.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.AIPageContent.GetImageBytes.Status",
        4 /* kCrossTreeQuery */, 1);
  }

  // 3. Non-Image Node
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        div_node_id, document.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.AIPageContent.GetImageBytes.Status",
        5 /* kNotAnImage */, 1);
  }

  // 4. Image resource error (broken image)
  {
    document.getElementById(AtomicString("img"))
        ->setAttribute(html_names::kSrcAttr,
                       AtomicString("data:image/jpeg;base64,invalid"));
    document.UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    test::RunPendingTasks();

    base::RunLoop run_loop;
    agent->GetImageBytes(
        image_node_id, document.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
    histogram_tester.ExpectBucketCount(
        "OptimizationGuide.AIPageContent.GetImageBytes.Status",
        6 /* kImageError */, 1);
  }
}

TEST_F(AIPageContentAgentTest, GetImageBytesDocumentMismatch) {
  base::HistogramTester histogram_tester;
  // Inline `src` and use block layout so neither `LoadHTMLString` nor APC
  // extraction lays out fallback alt text or inline struts (which would
  // trigger cold Fontconfig cache scans under ASan `--gtest_repeat` runs).
  String html(
      "<body>"
      "<img id='main-img' alt='main' style='display:block' src='IMAGE'>"
      "<iframe src='about:blank' style='display:block'></iframe>"
      "</body>");
  html.Replace("IMAGE", kSmallImage);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), html.Utf8(),
      url_test_helpers::ToKURL("http://foobar.com"));
  auto& main_doc = *helper_.LocalMainFrame()->GetFrame()->GetDocument();

  auto* iframe_element = To<HTMLIFrameElement>(
      main_doc.getElementsByTagName(AtomicString("iframe"))->item(0));
  ASSERT_TRUE(iframe_element);
  auto* iframe_doc = iframe_element->contentDocument();
  ASSERT_TRUE(iframe_doc);
  String iframe_html(
      "<img id='iframe-img' alt='subframe' style='display:block' src='IMAGE'>");
  iframe_html.Replace("IMAGE", kSmallImage);
  iframe_doc->body()->SetInnerHTMLWithoutTrustedTypes(iframe_html);

  test::RunPendingTasks();

  GetAIPageContentWithActionableElements();

  auto* agent = AIPageContentAgent::From(main_doc);
  ASSERT_TRUE(agent);

  int32_t main_img_id =
      DOMNodeIds::IdForNode(main_doc.getElementById(AtomicString("main-img")));
  int32_t iframe_img_id = DOMNodeIds::IdForNode(
      iframe_doc->getElementById(AtomicString("iframe-img")));

  // Main document token with subframe node ID must fail.
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        iframe_img_id, main_doc.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
  }

  // Subframe document token with main frame node ID must fail.
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        main_img_id, iframe_doc->Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_FALSE(result);
              run_loop.Quit();
            }));
    run_loop.Run();
  }

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.AIPageContent.GetImageBytes.Status",
      9 /* kDocumentMismatch */, 2);

  // Matching tokens succeed for both frames.
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        main_img_id, main_doc.Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_TRUE(result);
              if (result) {
                EXPECT_GT(result->image_bytes.size(), 0u);
                EXPECT_EQ(result->image_info->image_caption, "main");
              }
              run_loop.Quit();
            }));
    run_loop.Run();
  }
  {
    base::RunLoop run_loop;
    agent->GetImageBytes(
        iframe_img_id, iframe_doc->Token(),
        base::BindLambdaForTesting(
            [&](mojom::blink::AIPageContentImageBytesResultPtr result) {
              EXPECT_TRUE(result);
              if (result) {
                EXPECT_GT(result->image_bytes.size(), 0u);
                EXPECT_EQ(result->image_info->image_caption, "subframe");
              }
              run_loop.Quit();
            }));
    run_loop.Run();
  }

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.AIPageContent.GetImageBytes.Status", 0 /* kSuccess */,
      2);
}

class AIPageContentAgentTestTextEncoding : public AIPageContentAgentTest {
 private:
  // All of these tests assume the UTF-8 conversion feature is enabled.
  ScopedAIPageContentConvertNodeTextToUtf8ForTest enable_utf8_conversion_{true};
};

TEST_F(AIPageContentAgentTestTextEncoding, TextContentCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='wrong'>Hello</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* p = document.getElementById(AtomicString("wrong"));
  // Confirm that on the Blink side, we have a valid UTF-16 string.
  EXPECT_EQ(p->innerText(), String(u"Hello"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').innerText = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  auto* p_node = FindNodeBySelector("#wrong");
  CheckTextNode(*p_node->children_nodes[0], String(u"Hello\uFFFD"));
}

TEST_F(AIPageContentAgentTestTextEncoding, ImageCaptionCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <img id='wrong' alt='Hello'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* img = document.getElementById(AtomicString("wrong"));
  // Put an actual image in the node.
  img->setAttribute(html_names::kSrcAttr, AtomicString(kSmallImage));

  // Confirm that on the Blink side, we have a valid UTF-16 string.
  ASSERT_TRUE(IsA<HTMLImageElement>(*img));
  EXPECT_EQ(To<HTMLImageElement>(*img).AltText(), String(u"Hello"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').alt = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  auto* image_node = FindNodeBySelector("#wrong");
  CheckImageNode(*image_node, String(u"Hello\uFFFD"), KURL());
}

TEST_F(AIPageContentAgentTestTextEncoding, SVGRootCorrected) {
  ScopedAIPageContentLabelRemoveRedundantForTest removal(true);
  ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(false);

  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <svg id='wrongsvg' width='400' height='200'>"
      "    <text id='wrongtext' x='50%' y='50%' font-size='24'>"
      "      Hello SVG Text!"
      "    </text>"
      "  </svg>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
        document
          .getElementById('wrongsvg')
          .getElementById('wrongtext')
          .textContent = '      Hello\uD83D    '
      )"));

  for (bool include_subtree : {false, true}) {
    SCOPED_TRACE(include_subtree);
    ScopedAIPageContentIncludeSVGSubtreeForTest svg_subtree(include_subtree);
    GetAIPageContentWithActionableElements();

    const auto& svg = *ContentRootNode().children_nodes[0];
    ASSERT_TRUE(svg.content_attributes->svg_root_data);
    if (include_subtree) {
      EXPECT_TRUE(svg.content_attributes->svg_root_data->inner_text.empty());
      ASSERT_EQ(svg.children_nodes.size(), 1u);
      CheckTextNode(*svg.children_nodes[0], u"Hello\uFFFD");
    } else {
      EXPECT_EQ(svg.content_attributes->svg_root_data->inner_text,
                u"Hello\uFFFD");
      EXPECT_TRUE(svg.children_nodes.empty());
    }
  }
}

TEST_F(AIPageContentAgentTestTextEncoding, TableNameCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <table>"
      "     <caption id='wrong'>Hello</caption>"
      "  </table>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').innerText = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  const auto& table = *ContentRootNode().children_nodes[0];
  CheckTableNode(table, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, FormNameCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form id='wrong' name='Hello'>"
      "    <p>Greetings</p>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').name = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  const auto& form = *ContentRootNode().children_nodes[0];
  EXPECT_EQ(form.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kForm);
  EXPECT_EQ(form.content_attributes->form_data->form_name, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding,
       AriaFormControlPlaceholderCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='wrong' type='text' aria-required='true' "
      "aria-placeholder='Hello'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').ariaPlaceholder = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  const auto* input = FindNodeBySelector("#wrong");
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(input->content_attributes->form_control_data->placeholder,
            u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, TextFormControlValueCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='wrong' type='text' name='Username' value='Hello'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let input = document.getElementById('wrong');
          input.name = 'Username\uD83D';
          input.value = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  const auto* input = FindNodeBySelector("#wrong");
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  const mojom::blink::AIPageContentFormControlDataPtr& form_control_data =
      input->content_attributes->form_control_data;
  EXPECT_EQ(form_control_data->field_name, u"Username\uFFFD");
  EXPECT_EQ(form_control_data->field_value, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding,
       TextFormControlPlaceholderCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='wrong' type='text' name='Username' placeholder='Hello'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let input = document.getElementById('wrong');
          input.name = 'Username\uD83D';
          input.placeholder = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  const auto* input = FindNodeBySelector("#wrong");
  CheckFormControlNode(*input, mojom::blink::FormControlType::kInputText);
  const mojom::blink::AIPageContentFormControlDataPtr& form_control_data =
      input->content_attributes->form_control_data;
  EXPECT_EQ(form_control_data->field_name, u"Username\uFFFD");
  EXPECT_EQ(form_control_data->placeholder, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, SelectFormControlOptionsCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <select id='container'>"
      "    <option id='wrong' value='First'>Hello</option>"
      "  </select>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let option = document.getElementById('wrong');
          option.value = 'First\uD83D';
          option.text = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  const auto* select = FindNodeBySelector("#container");
  CheckFormControlNode(*select, mojom::blink::FormControlType::kSelectOne);
  const mojom::blink::AIPageContentFormControlDataPtr& form_control_data =
      select->content_attributes->form_control_data;
  EXPECT_EQ(form_control_data->select_options[0]->value, u"First\uFFFD");
  EXPECT_EQ(form_control_data->select_options[0]->text, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, MetadataCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head>"
      "  <meta id='wrong' name='Hello' content='World'>"
      "</head>"
      "<body>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let meta = document.getElementById('wrong');
          meta.name = 'Hello\uD83D';
          meta.content = 'World\uD83D';
      )"));

  auto options = GetAIPageContentOptionsForTest();
  options->mode = mojom::blink::AIPageContentMode::kActionableElements;
  options->max_meta_elements = 1;
  GetAIPageContent(std::move(options));

  const mojom::blink::AIPageContentMetaPtr& meta =
      Content()->frame_data->meta_data[0];
  EXPECT_EQ(meta->name, u"Hello\uFFFD");
  EXPECT_EQ(meta->content, u"World\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, AdditionalLabelsCorrected) {
  ScopedAIPageContentLabelRemoveRedundantForTest remove_redundant_labels(true);
  ScopedAIPageContentLabelExpandFallbackSourcesForTest additional_labels(true);
  ScopedAIPageContentIncludeSVGSubtreeForTest include_svg_subtree(true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<button id='button'></button>"
      "<button id='duplicate'></button>"
      "<input id='input' type='image'>"
      "<svg id='svg'><title id='title'></title><desc id='desc'></desc>"
      "<image id='svg-image' width='20' height='20'>"
      "<title id='image-title'></title></image></svg>",
      url_test_helpers::ToKURL("http://foobar.com"));
  // DOM text can contain unpaired Unicode surrogates. Replace them in fallback
  // labels and captions so Mojo can serialize the text, as it does for ARIA
  // labels.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"(
    document.getElementById('button').title = 'Tooltip\uD83D';
    document.getElementById('duplicate').title = 'Same\uD83D';
    document.getElementById('duplicate').textContent = 'Same\uD83D';
    document.getElementById('input').alt = 'Image\uD83D';
    document.getElementById('title').textContent = 'Chart\uD83D';
    document.getElementById('desc').textContent = 'Details\uD83D';
    document.getElementById('image-title').textContent = 'Caption\uD83D';
  )"));
  GetAIPageContentWithActionableElements();

  const auto* button = FindNodeBySelector("#button");
  ASSERT_TRUE(button);
  EXPECT_EQ(button->content_attributes->label, u"Tooltip\uFFFD");
  const auto* duplicate = FindNodeBySelector("#duplicate");
  ASSERT_TRUE(duplicate);
  EXPECT_TRUE(duplicate->content_attributes->label.empty());
  const auto* input = FindNodeBySelector("#input");
  ASSERT_TRUE(input);
  EXPECT_EQ(input->content_attributes->label, u"Image\uFFFD");
  const auto* svg = FindNodeBySelector("#svg");
  ASSERT_TRUE(svg);
  EXPECT_EQ(svg->content_attributes->label, u"Chart\uFFFD");
  ASSERT_TRUE(svg->content_attributes->svg_root_data);
  EXPECT_TRUE(svg->content_attributes->svg_root_data->inner_text.empty());
  const auto* image = FindNodeBySelector("#svg-image");
  ASSERT_TRUE(image);
  ASSERT_TRUE(image->content_attributes->image_info);
  EXPECT_EQ(image->content_attributes->image_info->image_caption,
            u"Caption\uFFFD");
  // Compare after replacing unpaired surrogates. The caption already has a
  // replacement character, while the DOM title still has the unpaired
  // surrogate.
  EXPECT_TRUE(image->content_attributes->label.empty());

  // Without a title, the description supplies the fallback label.
  helper_.LocalMainFrame()->ExecuteScript(
      WebScriptSource("document.getElementById('title').remove();"));
  GetAIPageContentWithActionableElements();
  const auto* svg_with_description = FindNodeBySelector("#svg");
  ASSERT_TRUE(svg_with_description);
  EXPECT_EQ(svg_with_description->content_attributes->label, u"Details\uFFFD");
  EXPECT_TRUE(svg_with_description->content_attributes->svg_root_data
                  ->inner_text.empty());
}

TEST_F(AIPageContentAgentTestTextEncoding, AriaLabelCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <button id='wrong' aria-label='Hello'></button>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let button = document.getElementById('wrong');
          button.ariaLabel = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  auto* button = FindNodeBySelector("#wrong");
  EXPECT_EQ(button->content_attributes->label, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, AriaLabeledByCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='wrong' style='display: none;'>Hello</div>"
      "  <input id='on' type='text' aria-labelledby='wrong'>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let div = document.getElementById('wrong');
          div.textContent = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  auto* input = FindNodeBySelector("#on");
  EXPECT_EQ(input->content_attributes->label, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding, FrameTitleCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head>"
      "  <title id='wrong'>Hello</title>"
      "</head>"
      "<body>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
          let title = document.getElementById('wrong');
          title.textContent = 'Hello\uD83D';
      )"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(Content()->frame_data->title, u"Hello\uFFFD");
}

TEST_F(AIPageContentAgentTestTextEncoding,
       FrameInteractionInfoSelectedTextCorrected) {
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='p1'>Paragraph 1</p>"
      "  <p id='p2'>Paragraph 2</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(
        const p1 = document.getElementById('p1');
        p1.innerText = 'Hello\uD83D'
        const p2 = document.getElementById('p2');

        const range = new Range();
        range.setStart(p1.childNodes[0], 0);
        range.setEnd(p2.childNodes[0], 4);
        const selection = window.getSelection();
        selection.removeAllRanges();
        selection.addRange(range);
      )"));

  GetAIPageContentWithActionableElements();

  EXPECT_EQ(
      Content()->frame_data->frame_interaction_info->selection->selected_text,
      u"Hello\uFFFD\n\nPara");
}

TEST_F(AIPageContentAgentTestTextEncoding, FlagDisabled) {
  ScopedAIPageContentConvertNodeTextToUtf8ForTest enable_utf8_conversion{false};
  // Start with a basic valid UTF-16 string.
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='wrong'>Hello</p>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  auto& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* p = document.getElementById(AtomicString("wrong"));
  // Confirm that on the Blink side, we have a valid UTF-16 string.
  EXPECT_EQ(p->innerText(), String(u"Hello"));

  // The only way to get an invalid UTF-16 string into the element is via
  // Javascript, which isn't required to match surrogates. In this case, the
  // unmatched surrogate is \uD83D. We also need to use a raw string so that the
  // unicode character is interpreted by Javascript, not CPP.
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(
      R"(document.getElementById('wrong').innerText = 'Hello\uD83D')"));

  GetAIPageContentWithActionableElements();

  auto* p_node = FindNodeBySelector("#wrong");
  const auto& text_attributes = *p_node->children_nodes[0]->content_attributes;
  EXPECT_EQ(text_attributes.attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);
  ASSERT_TRUE(text_attributes.text_info);

  // The last character should be 0xD83D.
  EXPECT_EQ(text_attributes.text_info->text_content.Span16().back(), 0xD83D);
}

TEST_F(AIPageContentAgentTest, DivWithWebkitTextSecurityRedactsAndPersists) {
  ScopedAIPageContentElementCSSRedactionForTest scoped_feature(
      /*enabled=*/true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='masked' style='-webkit-text-security: disc;'>secret</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  EXPECT_EQ(root.children_nodes.size(), 0u);

  // Now remove the masking style (simulating a "show password" eye icon).
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* div_element =
      To<HTMLDivElement>(document->getElementById(AtomicString("masked")));
  ASSERT_TRUE(div_element);
  div_element->setAttribute(html_names::kStyleAttr,
                            AtomicString("-webkit-text-security: none;"));

  // Ensure the DOM is updated.
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Extract again: the field should remain redacted since it was previously
  // classified as password-like.
  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  EXPECT_EQ(root2.children_nodes.size(), 0u);
}

TEST_F(AIPageContentAgentTest,
       FormWithWebkitTextSecuritySelectRedactsAndPersists) {
  ScopedAIPageContentElementCSSRedactionForTest scoped_feature(
      /*enabled=*/true);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <select id='masked' style='-webkit-text-security: disc;'>"
      "      <option value='Lorem'>Lorem Text</option>"
      "      <option value='Ipsum'>Ipsum Text</option>"
      "    </select>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& select = *form.children_nodes[0];
  CheckFormControlNode(select, mojom::blink::FormControlType::kSelectOne);
  EXPECT_EQ(
      select.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
  EXPECT_TRUE(
      select.content_attributes->form_control_data->select_options.empty());

  // Now remove the masking style.
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* select_element =
      To<HTMLSelectElement>(document->getElementById(AtomicString("masked")));
  ASSERT_TRUE(select_element);
  select_element->setAttribute(html_names::kStyleAttr,
                               AtomicString("-webkit-text-security: none;"));

  // Ensure the DOM is updated.
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Extract again: the field should remain redacted.
  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  const auto& form2 = *root2.children_nodes[0];
  const auto& select2 = *form2.children_nodes[0];
  CheckFormControlNode(select2, mojom::blink::FormControlType::kSelectOne);
  EXPECT_EQ(
      select2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
  EXPECT_TRUE(
      select2.content_attributes->form_control_data->select_options.empty());
}

class AIPageContentAgentTestElementCSSRedactionDisabled
    : public AIPageContentAgentTest {
 private:
  ScopedAIPageContentElementCSSRedactionForTest scoped_feature{false};
};

TEST_F(AIPageContentAgentTestElementCSSRedactionDisabled,
       DivWithWebkitTextSecurityNotRedacted) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <div id='masked' style='-webkit-text-security: disc;'>secret</div>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  // Since the feature is disabled, the div is flattened (it's generic)
  // and the text node is extracted without redaction.
  // Note: the text is still masked by the layout engine (bullets),
  // but it's not explicitly redacted by our logic.
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& text_node = *root.children_nodes[0];
  EXPECT_EQ(text_node.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kText);
  ASSERT_TRUE(text_node.content_attributes->text_info);
  // The text should be masked (bullets), but NOT redacted.
  // We check that it's not the original text and has the same length.
  EXPECT_NE(text_node.content_attributes->text_info->text_content, "secret");
  EXPECT_EQ(text_node.content_attributes->text_info->text_content.length(), 6u);
  EXPECT_EQ(text_node.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
}

TEST_F(AIPageContentAgentTestElementCSSRedactionDisabled,
       FormWithWebkitTextSecuritySelectNotRedacted) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <select id='masked' style='-webkit-text-security: disc;'>"
      "    <option value='Lorem'>Lorem Text</option>"
      "  </select>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  // root -> <select>
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& select = *root.children_nodes[0];
  CheckFormControlNode(select, mojom::blink::FormControlType::kSelectOne);
  EXPECT_EQ(select.content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  // Options should be present.
  EXPECT_FALSE(
      select.content_attributes->form_control_data->select_options.empty());
  EXPECT_EQ(select.content_attributes->form_control_data->select_options.size(),
            1u);
  EXPECT_EQ(
      select.content_attributes->form_control_data->select_options[0]->text,
      "Lorem Text");
}

TEST_F(AIPageContentAgentTestElementCSSRedactionDisabled,
       FormWithWebkitTextSecurityInputStillRedacted) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='masked' type='text' name='Enter secret' "
      "style='-webkit-text-security: disc;' value='supersecret'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& form = *root.children_nodes[0];
  ASSERT_EQ(form.children_nodes.size(), 1u);

  const auto& field = *form.children_nodes[0];
  CheckFormControlNode(field, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field.content_attributes->form_control_data->field_name,
            "Enter secret");
  EXPECT_EQ(field.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);

  // Now remove the masking style (simulating a "show password" eye icon).
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* input_element =
      To<HTMLInputElement>(document->getElementById(AtomicString("masked")));
  ASSERT_TRUE(input_element);
  input_element->setAttribute(html_names::kStyleAttr,
                              AtomicString("-webkit-text-security: none;"));

  // Ensure the DOM is updated.
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Extract again: the field should remain redacted since it was previously
  // classified as password-like.
  GetAIPageContent();

  const auto& root2 = ContentRootNode();
  ASSERT_EQ(root2.children_nodes.size(), 1u);
  const auto& form2 = *root2.children_nodes[0];
  ASSERT_EQ(form2.children_nodes.size(), 1u);
  const auto& field2 = *form2.children_nodes[0];
  CheckFormControlNode(field2, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(field2.content_attributes->form_control_data->field_value, nullptr);
  EXPECT_EQ(
      field2.content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS);
}

TEST_F(AIPageContentAgentTest, DetailsSummaryElementAriaExpandedOverride) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <details open>
        <summary id="open-summary" aria-expanded="false">Open Summary</summary>
      </details>
      <details>
        <summary id="closed-summary" aria-expanded="true">Closed Summary</summary>
      </details>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  for (const auto& [id, reason] :
       {std::pair{"open-summary", ClickabilityReason::kAriaExpandedFalse},
        std::pair{"closed-summary", ClickabilityReason::kAriaExpandedTrue}}) {
    Element* summary = document->getElementById(AtomicString(id));
    ASSERT_TRUE(summary);
    const auto* summary_node =
        FindNodeByDomNodeId(DOMNodeIds::IdForNode(summary));
    ASSERT_TRUE(summary_node);
    CheckFormControlNode(*summary_node,
                         mojom::blink::FormControlType::kButtonButton);
    CheckHitTestableAndInteractive(
        *summary_node, {ClickabilityReason::kClickableControl, reason});
  }
}

TEST_F(AIPageContentAgentTest, DetailsSummaryElement) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <details id="closed-details">
        <summary id="main-summary">Main Summary</summary>
        Closed content
      </details>
      <details open id="open-details">
        <summary id="open-summary">Open Summary</summary>
        <summary id="extra-summary">Extra Summary</summary>
        Open content
      </details>
      <summary id="standalone-summary">Standalone Summary</summary>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);

  // 1. Closed <details><summary>
  Element* main_summary =
      document->getElementById(AtomicString("main-summary"));
  ASSERT_TRUE(main_summary);
  const auto* main_summary_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(main_summary));
  ASSERT_TRUE(main_summary_node);
  CheckFormControlNode(*main_summary_node,
                       mojom::blink::FormControlType::kButtonButton);
  CheckHitTestableAndInteractive(*main_summary_node,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kAriaExpandedFalse});
  EXPECT_TRUE(main_summary_node->content_attributes->node_interaction_info
                  ->is_focusable);

  // 2. Open <details open><summary>
  Element* open_summary =
      document->getElementById(AtomicString("open-summary"));
  ASSERT_TRUE(open_summary);
  const auto* open_summary_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(open_summary));
  ASSERT_TRUE(open_summary_node);
  CheckFormControlNode(*open_summary_node,
                       mojom::blink::FormControlType::kButtonButton);
  CheckHitTestableAndInteractive(*open_summary_node,
                                 {ClickabilityReason::kClickableControl,
                                  ClickabilityReason::kAriaExpandedTrue});
  EXPECT_TRUE(open_summary_node->content_attributes->node_interaction_info
                  ->is_focusable);

  // 3. Non-main <summary> elements (a second <summary> inside <details> or a
  // standalone <summary> outside <details>) remain generic containers without
  // button form control data or clickability reasons.
  Element* extra_summary =
      document->getElementById(AtomicString("extra-summary"));
  ASSERT_TRUE(extra_summary);
  const auto* extra_summary_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(extra_summary));
  ASSERT_TRUE(extra_summary_node);
  CheckContainerNode(*extra_summary_node);
  ASSERT_TRUE(extra_summary_node->content_attributes->node_interaction_info);
  EXPECT_TRUE(extra_summary_node->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(extra_summary_node->content_attributes->node_interaction_info
                   ->is_focusable);

  Element* standalone_summary =
      document->getElementById(AtomicString("standalone-summary"));
  ASSERT_TRUE(standalone_summary);
  const auto* standalone_summary_node =
      FindNodeByDomNodeId(DOMNodeIds::IdForNode(standalone_summary));
  ASSERT_TRUE(standalone_summary_node);
  CheckContainerNode(*standalone_summary_node);
  ASSERT_TRUE(
      standalone_summary_node->content_attributes->node_interaction_info);
  EXPECT_TRUE(standalone_summary_node->content_attributes->node_interaction_info
                  ->clickability_reasons.empty());
  EXPECT_FALSE(standalone_summary_node->content_attributes
                   ->node_interaction_info->is_focusable);
}

TEST_F(AIPageContentAgentTest, ScriptToolsWithDebuggingAnnotationFiltered) {
  ScopedWebMCPForTest scoped_webmcp(/*enabled=*/true);
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(), "<body></body>",
      url_test_helpers::ToKURL("https://example.com"));
  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    document.modelContext.registerTool({
      name: "regular_tool",
      description: "A regular tool",
      execute: () => {},
    });
    document.modelContext.registerTool({
      name: "debugging_tool",
      description: "A tool for developer debugging",
      annotations: {debugging: true},
      execute: () => {},
    });
  )JS"));

  GetAIPageContent();
  Vector<String> names;
  for (const auto& tool : Content()->frame_data->script_tools) {
    names.push_back(tool->name);
  }
  EXPECT_THAT(names, testing::ElementsAre("regular_tool"));
}

TEST_F(AIPageContentAgentTest, ActionableModeEmitsElementsWithInterestingAria) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <span id="ext-label" hidden>Specifications</span>
        <span id="ext-label-2" hidden>Details</span>
        <span id="blank-label" hidden>   </span>
        <div style="height: 5000px"></div>
        <div id="heading" role="heading" aria-level="3">Heading</div>
        <div id="list" role="list">
          <div id="listitem" role="listitem">Item</div>
        </div>
        <div id="table" role="table">
          <div id="rowgroup" role="rowgroup">
            <div id="row" role="row">
              <div id="cell" role="cell">Value</div>
              <div id="gridcell" role="gridcell">Grid Value</div>
            </div>
          </div>
        </div>
        <div id="tablist" role="tablist"><p>Tabs</p></div>
        <div id="listbox" role="listbox"><p>Options</p></div>
        <div id="inert-listbox" role="listbox" inert><p>Inert Options</p></div>
        <div id="grid" role="grid"><p>Grid</p></div>
        <div id="toolbar" role="toolbar"><p>Toolbar</p></div>
        <div id="combobox" role="combobox"><p>Combo</p></div>
        <div id="group" role="group"><p>Group</p></div>
        <div id="aria-img" role="img"><p>Graphic</p></div>
        <div id="aria-label-div" aria-label="Filters"><p>Price range</p></div>
        <div id="aria-labelledby-div" aria-labelledby="ext-label">
          <p>Details</p>
        </div>
        <div id="aria-labeledby-div" aria-labeledby="ext-label">
          <p>Legacy spelling</p>
        </div>
        <div id="idl-labelledby-div"><p>IDL</p></div>
        <custom-internals-label id="internals-label-el" style="display: block">
          <p>Internals label</p>
        </custom-internals-label>
        <custom-internals-labelledby id="internals-labelledby-el"
                                     style="display: block">
          <p>Internals labelledby</p>
        </custom-internals-labelledby>
        <div id="combined-aria-label" aria-label="Primary"
             aria-labelledby="blank-label ext-label ext-label-2">
          <p>Combined</p>
        </div>
        <div id="whitespace-label-with-labelledby" aria-label="   "
             aria-labelledby="blank-label ext-label">
          <p>Fallthrough</p>
        </div>
        <div id="labeled-presentation" role="presentation"
             aria-label="Labeled Wrapper"><p>Wrapped</p></div>
        <p id="kept-labeled-p" aria-labelledby="ext-label">Kept</p>
        <p id="kept-idl-p">Kept IDL</p>
        <div id="plain-div"><p>Plain</p></div>
        <div id="role-none" role="none"><p>None</p></div>
        <div id="role-presentation" role="presentation"><p>Presentation</p></div>
        <div id="role-generic" role="generic"><p>Generic</p></div>
        <div id="role-invalid" role="not-a-role"><p>Invalid</p></div>
        <div id="whitespace-label" aria-label="   "><p>Blank</p></div>
        <div id="empty-labelledby" aria-labelledby="blank-label"><p>Empty</p></div>
        <div id="missing-labelledby" aria-labelledby="does-not-exist">
          <p>Missing</p>
        </div>
        <div id="title-only" title="Tooltip"><p>Title</p></div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
    const extLabel = document.getElementById('ext-label');
    document.getElementById('idl-labelledby-div').ariaLabelledByElements =
        [extLabel];
    document.getElementById('kept-idl-p').ariaLabelledByElements =
        [extLabel];

    customElements.define('custom-internals-label', class extends HTMLElement {
      constructor() {
        super();
        const internals = this.attachInternals();
        internals.ariaLabel = 'Custom Label';
      }
    });
    customElements.define('custom-internals-labelledby',
                          class extends HTMLElement {
      constructor() {
        super();
        const internals = this.attachInternals();
        internals.ariaLabelledByElements = [extLabel];
      }
    });
  )JS"));

  using Role = ax::mojom::blink::Role;
  static constexpr struct {
    const char* selector;
    Role expected_role;
    bool kept_by_clickability = false;
  } kRoleContainers[] = {
      {"#heading", Role::kHeading},
      {"#list", Role::kList},
      {"#listitem", Role::kListItem},
      {"#table", Role::kTable},
      {"#rowgroup", Role::kRowGroup},
      {"#row", Role::kRow},
      {"#cell", Role::kCell},
      {"#gridcell", Role::kGridCell},
      {"#tablist", Role::kTabList},
      {"#listbox", Role::kListBox, /*kept_by_clickability=*/true},
      {"#inert-listbox", Role::kListBox},
      {"#grid", Role::kGrid},
      {"#toolbar", Role::kToolbar},
      {"#combobox", Role::kComboBoxGrouping},
      {"#group", Role::kGroup},
      {"#aria-img", Role::kImage},
  };

  static constexpr struct {
    const char* selector;
    const char* expected_label;
  } kLabeledContainers[] = {
      {"#aria-label-div", "Filters"},
      {"#aria-labelledby-div", "Specifications"},
      {"#aria-labeledby-div", "Specifications"},
      {"#idl-labelledby-div", "Specifications"},
      {"#internals-label-el", "Custom Label"},
      {"#internals-labelledby-el", "Specifications"},
      {"#combined-aria-label", "Primary Specifications Details"},
      {"#whitespace-label-with-labelledby", "Specifications"},
      {"#labeled-presentation", "Labeled Wrapper"},
  };

  // Actionable mode emits off-viewport elements with semantic ARIA roles or
  // explicit ARIA labels while skipping presentational/generic wrappers.
  GetAIPageContentWithActionableElements();

  for (const auto& test_case : kRoleContainers) {
    SCOPED_TRACE(test_case.selector);
    const auto* node = FindNodeBySelector(test_case.selector);
    ASSERT_TRUE(node);
    CheckContainerNode(*node);
    EXPECT_EQ(node->content_attributes->aria_role, test_case.expected_role);
    ASSERT_TRUE(node->content_attributes->geometry);
    EXPECT_TRUE(
        node->content_attributes->geometry->visible_bounding_box.IsEmpty());
  }

  for (const auto& test_case : kLabeledContainers) {
    SCOPED_TRACE(test_case.selector);
    const auto* node = FindNodeBySelector(test_case.selector);
    ASSERT_TRUE(node);
    CheckContainerNode(*node);
    EXPECT_EQ(node->content_attributes->label, test_case.expected_label);
    ASSERT_TRUE(node->content_attributes->geometry);
    EXPECT_TRUE(
        node->content_attributes->geometry->visible_bounding_box.IsEmpty());
  }

  for (const char* skipped_selector :
       {"#plain-div", "#role-none", "#role-presentation", "#role-generic",
        "#role-invalid", "#whitespace-label", "#empty-labelledby",
        "#missing-labelledby", "#title-only"}) {
    SCOPED_TRACE(skipped_selector);
    ExpectSelectorNotInApcOutput(skipped_selector);
  }

  // Default mode does not emit aria_role or label, so it should not add extra
  // kContainer nodes for these off-viewport wrappers.
  GetAIPageContent();
  for (const auto& test_case : kRoleContainers) {
    SCOPED_TRACE(test_case.selector);
    ExpectSelectorNotInApcOutput(test_case.selector);
  }
  for (const auto& test_case : kLabeledContainers) {
    SCOPED_TRACE(test_case.selector);
    ExpectSelectorNotInApcOutput(test_case.selector);
  }

  // With the killswitch disabled, off-viewport ARIA-only containers are skipped
  // again (except clickable non-inert roles like #listbox, which still have
  // node_interaction_info), while already-kept elements still compute explicit
  // ARIA labels.
  {
    ScopedAIPageContentEmitInterestingAriaForTest disable_feature(false);
    GetAIPageContentWithActionableElements();
    for (const auto& test_case : kRoleContainers) {
      SCOPED_TRACE(test_case.selector);
      if (test_case.kept_by_clickability) {
        EXPECT_NE(FindNodeBySelector(test_case.selector), nullptr);
      } else {
        ExpectSelectorNotInApcOutput(test_case.selector);
      }
    }
    for (const auto& test_case : kLabeledContainers) {
      SCOPED_TRACE(test_case.selector);
      ExpectSelectorNotInApcOutput(test_case.selector);
    }
    const auto* kept_labeled_p = FindNodeBySelector("#kept-labeled-p");
    ASSERT_TRUE(kept_labeled_p);
    EXPECT_EQ(kept_labeled_p->content_attributes->label, "Specifications");
    const auto* kept_idl_p = FindNodeBySelector("#kept-idl-p");
    ASSERT_TRUE(kept_idl_p);
    EXPECT_EQ(kept_idl_p->content_attributes->label, "Specifications");
  }
}

// Tests that native `<input type="range">` and `<input type="number">`
// controls populate `range_data` with HTML bounds, step, and unredacted
// numeric values, and respect `aria-valuetext` and redaction.
TEST_F(AIPageContentAgentTest, NativeRangeAndNumberInputsPopulateRangeData) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <input id='range-default' type='range'>
          <input id='range-custom' type='range' min='-10' max='20' step='2.5'
                 value='5' aria-valuetext='5 units'>
          <input id='range-step-any' type='range' min='0' max='1' step='any'
                 value='0.25'>
          <input id='number-bounded' type='number' min='1' max='10' step='0.5'
                 value='3.5'>
          <input id='number-unbounded' type='number'>
          <input id='number-step-any' type='number' step='any' value='42'>
          <input id='number-tiny-step' type='number' step='1e-400' value='5'>
          <input id='number-masked' type='number' min='0' max='9999' step='1'
                 value='1234' aria-valuetext='secret'
                 style='-webkit-text-security: disc'>
          <input id='number-masked-step-any' type='number' step='any'
                 value='1234' style='-webkit-text-security: disc'>
          <input id='number-step-any-aria' type='number' step='any'
                 role='spinbutton' aria-valuenow='99'>
          <input id='number-inverted' type='number' min='10' max='5' value='7'>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  // <input type='range'> gets HTML spec defaults (0..100, step 1, value 50).
  const auto* range_default = FindNodeBySelector("#range-default");
  ASSERT_TRUE(range_default);
  CheckFormControlNode(*range_default,
                       mojom::blink::FormControlType::kInputRange);
  ASSERT_TRUE(range_default->content_attributes->range_data);
  EXPECT_EQ(range_default->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(range_default->content_attributes->range_data->max_value, 100.0);
  EXPECT_EQ(range_default->content_attributes->range_data->current_value, 50.0);
  EXPECT_EQ(range_default->content_attributes->range_data->step, 1.0);
  EXPECT_EQ(range_default->content_attributes->form_control_data->field_value,
            "50");

  const auto* range_custom = FindNodeBySelector("#range-custom");
  ASSERT_TRUE(range_custom);
  ASSERT_TRUE(range_custom->content_attributes->range_data);
  EXPECT_EQ(range_custom->content_attributes->range_data->min_value, -10.0);
  EXPECT_EQ(range_custom->content_attributes->range_data->max_value, 20.0);
  EXPECT_EQ(range_custom->content_attributes->range_data->current_value, 5.0);
  EXPECT_EQ(range_custom->content_attributes->range_data->step, 2.5);
  EXPECT_EQ(range_custom->content_attributes->form_control_data->field_value,
            "5 units");

  const auto* range_step_any = FindNodeBySelector("#range-step-any");
  ASSERT_TRUE(range_step_any);
  ASSERT_TRUE(range_step_any->content_attributes->range_data);
  EXPECT_EQ(range_step_any->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(range_step_any->content_attributes->range_data->max_value, 1.0);
  EXPECT_EQ(range_step_any->content_attributes->range_data->current_value,
            0.25);
  EXPECT_FALSE(
      range_step_any->content_attributes->range_data->step.has_value());

  const auto* number_bounded = FindNodeBySelector("#number-bounded");
  ASSERT_TRUE(number_bounded);
  CheckFormControlNode(*number_bounded,
                       mojom::blink::FormControlType::kInputNumber);
  ASSERT_TRUE(number_bounded->content_attributes->range_data);
  EXPECT_EQ(number_bounded->content_attributes->range_data->min_value, 1.0);
  EXPECT_EQ(number_bounded->content_attributes->range_data->max_value, 10.0);
  EXPECT_EQ(number_bounded->content_attributes->range_data->current_value, 3.5);
  EXPECT_EQ(number_bounded->content_attributes->range_data->step, 0.5);

  // <input type='number'> without min/max has no bounds and no current value,
  // while keeping HTML's effective step of 1.
  const auto* number_unbounded = FindNodeBySelector("#number-unbounded");
  ASSERT_TRUE(number_unbounded);
  ASSERT_TRUE(number_unbounded->content_attributes->range_data);
  EXPECT_FALSE(
      number_unbounded->content_attributes->range_data->min_value.has_value());
  EXPECT_FALSE(
      number_unbounded->content_attributes->range_data->max_value.has_value());
  EXPECT_FALSE(number_unbounded->content_attributes->range_data->current_value
                   .has_value());
  EXPECT_EQ(number_unbounded->content_attributes->range_data->step, 1.0);

  const auto* number_step_any = FindNodeBySelector("#number-step-any");
  ASSERT_TRUE(number_step_any);
  ASSERT_TRUE(number_step_any->content_attributes->range_data);
  EXPECT_FALSE(
      number_step_any->content_attributes->range_data->min_value.has_value());
  EXPECT_FALSE(
      number_step_any->content_attributes->range_data->max_value.has_value());
  EXPECT_EQ(number_step_any->content_attributes->range_data->current_value,
            42.0);
  EXPECT_FALSE(
      number_step_any->content_attributes->range_data->step.has_value());

  // Extreme `blink::Decimal` steps that underflow `double` to `0.0` fall back
  // to the HTML default step of `1.0` rather than omitting `step`.
  const auto* number_tiny_step = FindNodeBySelector("#number-tiny-step");
  ASSERT_TRUE(number_tiny_step);
  ASSERT_TRUE(number_tiny_step->content_attributes->range_data);
  EXPECT_EQ(number_tiny_step->content_attributes->range_data->step, 1.0);
  EXPECT_EQ(number_tiny_step->content_attributes->range_data->current_value,
            5.0);

  // Redacted inputs keep structural bounds/step but redact `current_value` and
  // `field_value`.
  const auto* number_masked = FindNodeBySelector("#number-masked");
  ASSERT_TRUE(number_masked);
  ASSERT_TRUE(number_masked->content_attributes->range_data);
  EXPECT_EQ(number_masked->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(number_masked->content_attributes->range_data->max_value, 9999.0);
  EXPECT_EQ(number_masked->content_attributes->range_data->step, 1.0);
  EXPECT_FALSE(
      number_masked->content_attributes->range_data->current_value.has_value());
  EXPECT_TRUE(number_masked->content_attributes->form_control_data->field_value
                  .IsNull());

  // Redacting the only populated field (`current_value`) omits `range_data`.
  const auto* number_masked_step_any =
      FindNodeBySelector("#number-masked-step-any");
  ASSERT_TRUE(number_masked_step_any);
  EXPECT_FALSE(number_masked_step_any->content_attributes->range_data);

  // Native range/number inputs with empty `range_data` do not fall back to
  // ARIA range extraction even when annotated with an ARIA range role.
  const auto* number_step_any_aria =
      FindNodeBySelector("#number-step-any-aria");
  ASSERT_TRUE(number_step_any_aria);
  EXPECT_FALSE(number_step_any_aria->content_attributes->range_data);

  // Inverted bounds (`max < min`) clamp `max_value` to `min_value`.
  const auto* number_inverted = FindNodeBySelector("#number-inverted");
  ASSERT_TRUE(number_inverted);
  ASSERT_TRUE(number_inverted->content_attributes->range_data);
  EXPECT_EQ(number_inverted->content_attributes->range_data->min_value, 10.0);
  EXPECT_EQ(number_inverted->content_attributes->range_data->max_value, 10.0);

  // Clearing a previously masked input transitions `redaction_decision` to
  // `kUnredacted_EmptyCustomPassword`, which must still suppress
  // `aria-valuetext`.
  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* masked_input = To<HTMLInputElement>(
      document->getElementById(AtomicString("number-masked")));
  ASSERT_TRUE(masked_input);
  masked_input->SetValue(g_empty_string);
  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  GetAIPageContent();
  const auto* number_masked_cleared = FindNodeBySelector("#number-masked");
  ASSERT_TRUE(number_masked_cleared);
  EXPECT_EQ(number_masked_cleared->content_attributes->redaction_decision,
            mojom::blink::AIPageContentRedactionDecision::
                kUnredacted_EmptyCustomPassword);
  EXPECT_EQ(
      number_masked_cleared->content_attributes->form_control_data->field_value,
      "");
}

// Tests that ARIA range widgets (`slider`, `spinbutton`, `progressbar`,
// `meter`, `scrollbar`) populate `range_data` from explicit ARIA numeric
// attributes (including `<input type="text" role="spinbutton">`), respect
// redaction on password inputs, and omit non-numeric or empty range metadata.
TEST_F(AIPageContentAgentTest, AriaRangeWidgetsPopulateRangeData) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
        <body>
          <div id='slider' role='slider' tabindex='0' aria-valuemin='0'
               aria-valuemax='10' aria-valuenow='4.5'
               aria-valuetext='4.5 stars'></div>
          <div id='spinbutton' role='spinbutton' tabindex='0'
               aria-valuemin='-5' aria-valuemax='5' aria-valuenow='-2'></div>
          <input id='text-spinbutton' type='text' role='spinbutton'
                 aria-valuemin='1' aria-valuemax='12' aria-valuenow='6'
                 value='6'>
          <input id='password-slider' type='password' role='slider'
                 aria-valuemin='0' aria-valuemax='10' aria-valuenow='5'
                 value='secret'>
          <div id='progressbar' role='progressbar' aria-valuemin='0'
               aria-valuemax='100' aria-valuenow='75'></div>
          <div id='meter' role='meter' aria-valuemin='0' aria-valuemax='1'
               aria-valuenow='0.8'></div>
          <div id='scrollbar' role='scrollbar' aria-controls='target'
               aria-valuemin='0' aria-valuemax='200' aria-valuenow='40'></div>
          <div id='invalid-num' role='slider' aria-valuenow='abc'
               aria-valuetext='high'></div>
          <div id='unannotated-progressbar' role='progressbar'></div>
          <div id='button-valuenow' role='button' aria-valuenow='5'>Click</div>
          <div id='overflow-slider' role='slider' aria-valuemin='0'
               aria-valuemax='1e400' aria-valuenow='5'></div>
          <div id='inverted-slider' role='slider' aria-valuemin='10'
               aria-valuemax='5' aria-valuenow='7'></div>
          <div id='target'></div>
        </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContentWithActionableElements();

  const auto* slider = FindNodeBySelector("#slider");
  ASSERT_TRUE(slider);
  CheckContainerNode(*slider);
  EXPECT_EQ(slider->content_attributes->aria_role,
            ax::mojom::blink::Role::kSlider);
  ASSERT_TRUE(slider->content_attributes->range_data);
  EXPECT_EQ(slider->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(slider->content_attributes->range_data->max_value, 10.0);
  EXPECT_EQ(slider->content_attributes->range_data->current_value, 4.5);
  EXPECT_FALSE(slider->content_attributes->range_data->step.has_value());

  const auto* spinbutton = FindNodeBySelector("#spinbutton");
  ASSERT_TRUE(spinbutton);
  CheckContainerNode(*spinbutton);
  EXPECT_EQ(spinbutton->content_attributes->aria_role,
            ax::mojom::blink::Role::kSpinButton);
  ASSERT_TRUE(spinbutton->content_attributes->range_data);
  EXPECT_EQ(spinbutton->content_attributes->range_data->min_value, -5.0);
  EXPECT_EQ(spinbutton->content_attributes->range_data->max_value, 5.0);
  EXPECT_EQ(spinbutton->content_attributes->range_data->current_value, -2.0);

  // `<input type="text" role="spinbutton">` gets ARIA `range_data`, while
  // `<input type="password" role="slider">` stays redacted.
  const auto* text_spinbutton = FindNodeBySelector("#text-spinbutton");
  ASSERT_TRUE(text_spinbutton);
  CheckFormControlNode(*text_spinbutton,
                       mojom::blink::FormControlType::kInputText);
  ASSERT_TRUE(text_spinbutton->content_attributes->range_data);
  EXPECT_EQ(text_spinbutton->content_attributes->range_data->min_value, 1.0);
  EXPECT_EQ(text_spinbutton->content_attributes->range_data->max_value, 12.0);
  EXPECT_EQ(text_spinbutton->content_attributes->range_data->current_value,
            6.0);

  const auto* password_slider = FindNodeBySelector("#password-slider");
  ASSERT_TRUE(password_slider);
  EXPECT_FALSE(password_slider->content_attributes->range_data);

  const auto* progressbar = FindNodeBySelector("#progressbar");
  ASSERT_TRUE(progressbar);
  CheckContainerNode(*progressbar);
  ASSERT_TRUE(progressbar->content_attributes->range_data);
  EXPECT_EQ(progressbar->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(progressbar->content_attributes->range_data->max_value, 100.0);
  EXPECT_EQ(progressbar->content_attributes->range_data->current_value, 75.0);

  const auto* meter = FindNodeBySelector("#meter");
  ASSERT_TRUE(meter);
  CheckContainerNode(*meter);
  ASSERT_TRUE(meter->content_attributes->range_data);
  EXPECT_EQ(meter->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(meter->content_attributes->range_data->max_value, 1.0);
  EXPECT_EQ(meter->content_attributes->range_data->current_value, 0.8);

  const auto* scrollbar = FindNodeBySelector("#scrollbar");
  ASSERT_TRUE(scrollbar);
  CheckContainerNode(*scrollbar);
  ASSERT_TRUE(scrollbar->content_attributes->range_data);
  EXPECT_EQ(scrollbar->content_attributes->range_data->min_value, 0.0);
  EXPECT_EQ(scrollbar->content_attributes->range_data->max_value, 200.0);
  EXPECT_EQ(scrollbar->content_attributes->range_data->current_value, 40.0);

  // Non-numeric `aria-valuenow` is ignored rather than coerced to 0.
  const auto* invalid_num = FindNodeBySelector("#invalid-num");
  ASSERT_TRUE(invalid_num);
  CheckContainerNode(*invalid_num);
  EXPECT_FALSE(invalid_num->content_attributes->range_data);

  // Unannotated ARIA range widgets do not emit empty `range_data`.
  const auto* unannotated = FindNodeBySelector("#unannotated-progressbar");
  ASSERT_TRUE(unannotated);
  EXPECT_FALSE(unannotated->content_attributes->range_data);

  // Non-range roles ignore `aria-valuenow`.
  const auto* button_valuenow = FindNodeBySelector("#button-valuenow");
  ASSERT_TRUE(button_valuenow);
  EXPECT_FALSE(button_valuenow->content_attributes->range_data);

  // Overflowing ARIA numeric attributes are dropped as non-finite.
  const auto* overflow_slider = FindNodeBySelector("#overflow-slider");
  ASSERT_TRUE(overflow_slider);
  ASSERT_TRUE(overflow_slider->content_attributes->range_data);
  EXPECT_EQ(overflow_slider->content_attributes->range_data->min_value, 0.0);
  EXPECT_FALSE(
      overflow_slider->content_attributes->range_data->max_value.has_value());
  EXPECT_EQ(overflow_slider->content_attributes->range_data->current_value,
            5.0);

  // Inverted ARIA bounds (`aria-valuemax < aria-valuemin`) clamp `max_value`
  // to `min_value`.
  const auto* inverted_slider = FindNodeBySelector("#inverted-slider");
  ASSERT_TRUE(inverted_slider);
  ASSERT_TRUE(inverted_slider->content_attributes->range_data);
  EXPECT_EQ(inverted_slider->content_attributes->range_data->min_value, 10.0);
  EXPECT_EQ(inverted_slider->content_attributes->range_data->max_value, 10.0);
  EXPECT_EQ(inverted_slider->content_attributes->range_data->current_value,
            7.0);
}

class ScopedTestAutofillClient final : public WebAutofillClient {
  STACK_ALLOCATED();

 public:
  explicit ScopedTestAutofillClient(WebLocalFrame& frame)
      : frame_(frame), previous_client_(frame.AutofillClient()) {
    frame_.SetAutofillClient(this);
  }
  ~ScopedTestAutofillClient() override {
    frame_.SetAutofillClient(previous_client_);
  }

  bool IsAutofillableElement(const WebFormControlElement&) const override {
    return true;
  }

 private:
  WebLocalFrame& frame_;
  WebAutofillClient* previous_client_;
};

// Regression test for crbug.com/593895757. Verifies default-mode redaction
// geometry falls back to layout-based mapping when LayoutObjects are
// re-attached without PrePaint running.
TEST_F(AIPageContentAgentTest,
       DefaultModeRedactionGeometryAfterLayoutReattach) {
  ScopedTestAutofillClient autofill_client(*helper_.LocalMainFrame());
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        html, body { margin: 0; }
        input, #masked {
          position: absolute; box-sizing: border-box; border: 0; padding: 0;
          margin: 0;
        }
        #otp { left: 200px; top: 150px; width: 320px; height: 80px; }
        #pwd { left: 240px; top: 350px; width: 280px; height: 50px; }
        #masked {
          left: 260px; top: 430px; width: 200px; height: 40px;
          -webkit-text-security: disc;
        }
      </style>
      <body>
        <form>
          <input id="otp" autocomplete="one-time-code" value="123456">
          <input id="pwd" type="password" value="sample_text">
        </form>
        <div id="masked">sample_text</div>
        <p id="plain">plain</p>
      </body>)HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);

  auto reattach_elements = [&]() {
    document->View()->UpdateAllLifecyclePhasesForTest();
    ASSERT_TRUE(document->GetLayoutView()
                    ->FirstFragment()
                    .HasLocalBorderBoxProperties());
    helper_.LocalMainFrame()->ExecuteScript(WebScriptSource(R"JS(
      for (const id of ['otp', 'pwd', 'masked']) {
        const el = document.getElementById(id);
        el.style.display = 'none';
        el.offsetTop;
        el.style.display = 'block';
      }
    )JS"));
    ASSERT_LT(document->Lifecycle().GetState(),
              DocumentLifecycle::kPrePaintClean);
  };
  auto expect_rect = [&](const char* selector, const gfx::Rect& rect) {
    SCOPED_TRACE(selector);
    const auto* node = FindNodeByDomNodeId(*Content()->root_node,
                                           GetDomNodeIdForSelector(selector));
    ASSERT_TRUE(node);
    ASSERT_TRUE(node->content_attributes->geometry);
    CheckGeometry(*node, rect, rect);
  };
  auto expect_no_geometry = [&](const char* selector) {
    SCOPED_TRACE(selector);
    const auto* node = FindNodeBySelector(selector);
    ASSERT_TRUE(node);
    EXPECT_FALSE(node->content_attributes->geometry);
  };

  // 1. OTP redaction stays layout-clean and maps accurately (not (0, 0)).
  ASSERT_NO_FATAL_FAILURE(reattach_elements());
  {
    SCOPED_TRACE("1. OTP redaction");
    auto options = GetAIPageContentOptionsForTest();
    options->include_otps_for_redaction = true;
    GetAIPageContent(std::move(options));
    EXPECT_EQ(document->Lifecycle().GetState(),
              DocumentLifecycle::kLayoutClean);
    ASSERT_NO_FATAL_FAILURE(expect_rect("#otp", gfx::Rect(200, 150, 320, 80)));
    ASSERT_NO_FATAL_FAILURE(expect_no_geometry("#plain"));
  }

  // 2. Password & CSS-masked redaction (CollectGeometryForRedactedNodes).
  ASSERT_NO_FATAL_FAILURE(reattach_elements());
  {
    SCOPED_TRACE("2. Password and CSS-masked redaction");
    auto options = GetAIPageContentOptionsForTest();
    options->include_passwords_for_redaction = true;
    GetAIPageContent(std::move(options));
    EXPECT_EQ(document->Lifecycle().GetState(),
              DocumentLifecycle::kLayoutClean);
    ASSERT_NO_FATAL_FAILURE(expect_no_geometry("#pwd"));
    ASSERT_NO_FATAL_FAILURE(expect_no_geometry("#plain"));
    EXPECT_THAT(Content()->visible_bounding_boxes_for_password_redaction,
                testing::UnorderedElementsAre(gfx::Rect(240, 350, 280, 50),
                                              gfx::Rect(260, 430, 200, 40)));
  }

  // 3. Actionable mode with postponed lifecycle transitions at kLayoutClean
  // falls back to layout-based geometry when
  // UpdateAllLifecyclePhasesExceptPaint() returns false.
  ASSERT_NO_FATAL_FAILURE(reattach_elements());
  document->View()->UpdateLifecycleToLayoutClean(DocumentUpdateReason::kTest);
  {
    SCOPED_TRACE("3. Actionable mode with postponed lifecycle transitions");
    DocumentLifecycle::PostponeTransitionScope postpone(document->Lifecycle());
    GetAIPageContentWithActionableElements();
    EXPECT_EQ(document->Lifecycle().GetState(),
              DocumentLifecycle::kLayoutClean);
    ASSERT_NO_FATAL_FAILURE(expect_rect("#otp", gfx::Rect(200, 150, 320, 80)));
  }

  // 4. Killswitch disabled reverts to GeometryMapper at kLayoutClean ((0, 0)).
  ASSERT_NO_FATAL_FAILURE(reattach_elements());
  {
    SCOPED_TRACE("4. Killswitch disabled");
    ScopedAIPageContentRequirePrePaintCleanForGeometryMapperForTest
        disable_feature(false);
    auto options = GetAIPageContentOptionsForTest();
    options->include_otps_for_redaction = true;
    GetAIPageContent(std::move(options));
    ASSERT_NO_FATAL_FAILURE(expect_rect("#otp", gfx::Rect(0, 0, 320, 80)));
  }
}

TEST_F(AIPageContentAgentTest,
       DefaultModeMainFrameAccessibilityFocusAfterLayoutChange) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<style>html,body{margin:0}#target{position:absolute;left:180px;"
      "top:120px;width:150px;height:40px;box-sizing:border-box;border:0;"
      "padding:0;margin:0}</style>"
      "<body><button id='target'>button</button><p id='other'>other</p></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* main_doc = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(main_doc);
  main_doc->View()->UpdateAllLifecyclePhasesForTest();

  auto context = std::make_unique<AXContext>(*main_doc, ui::kAXModeComplete);
  auto* ax_cache = To<AXObjectCacheImpl>(main_doc->ExistingAXObjectCache());
  ASSERT_TRUE(ax_cache);
  ax_cache->UpdateAXForAllDocuments();

  Element* button = main_doc->getElementById(AtomicString("target"));
  ASSERT_TRUE(button);
  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kSetAccessibilityFocus;
  auto* button_ax_object = ax_cache->Get(button);
  ASSERT_TRUE(button_ax_object);
  button_ax_object->PerformAction(action_data);
  ASSERT_EQ(ax_cache->GetAccessibilityFocus(), button);

  button->setAttribute(html_names::kStyleAttr,
                       AtomicString("left: 240px; top: 160px;"));
  main_doc->View()->UpdateLifecycleToLayoutClean(DocumentUpdateReason::kTest);
  ASSERT_EQ(main_doc->Lifecycle().GetState(), DocumentLifecycle::kLayoutClean);

  GetAIPageContent();

  EXPECT_EQ(main_doc->Lifecycle().GetState(), DocumentLifecycle::kLayoutClean);
  const auto* button_node = FindNodeByDomNodeId(DOMNodeIds::IdForNode(button));
  ASSERT_TRUE(button_node);
  ASSERT_TRUE(button_node->content_attributes->geometry);
  CheckGeometry(*button_node, gfx::Rect(240, 160, 150, 40),
                gfx::Rect(240, 160, 150, 40));
  const auto* other_node = FindNodeBySelector("#other");
  ASSERT_TRUE(other_node);
  EXPECT_FALSE(other_node->content_attributes->geometry);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AIPageContentAgentTest, PopupRedactionGeometryAfterLayoutReattach) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<select id='opener'><option>Option</option></select>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document& document = *helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* opener =
      To<HTMLSelectElement>(document.getElementById(AtomicString("opener")));
  auto* menu = MakeGarbageCollected<InternalPopupMenu>(
      MakeGarbageCollected<EmptyChromeClient>(), *opener);
  WebPagePopupImpl* popup =
      document.GetPage()->GetChromeClient().GetWebView()->OpenPagePopup(menu);
  ASSERT_TRUE(popup);
  base::ScopedClosureRunner close_popup(
      base::BindLambdaForTesting([&]() { popup->ClosePopup(); }));
  popup->DidShowPopup();
  popup->Resize(gfx::Size(200, 200));

  Document& popup_document = *popup->GetDocument().Unwrap<Document>();
  popup_document.body()->setAttribute(html_names::kStyleAttr,
                                      AtomicString("margin: 0;"));
  popup_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<button id='popup-btn' style='position:absolute;left:10px;top:20px;"
      "width:80px;height:30px;box-sizing:border-box;border:0;padding:0;"
      "margin:0'>Pick</button>"
      "<input id='popup-pwd' type='password' value='secret' style='"
      "position:absolute;left:30px;top:70px;width:90px;height:25px;"
      "box-sizing:border-box;border:0;padding:0;margin:0'>");

  popup_document.View()->UpdateAllLifecyclePhasesForTest();
  const DOMNodeId btn_id =
      popup_document.getElementById(AtomicString("popup-btn"))->GetDomNodeId();
  Element* popup_pwd = popup_document.getElementById(AtomicString("popup-pwd"));
  ASSERT_TRUE(popup_pwd);

  // Re-attach the popup password input so its fragment paint offset resets to
  // (0, 0).
  popup_pwd->setAttribute(
      html_names::kStyleAttr,
      AtomicString("display:none;position:absolute;left:30px;top:70px;"
                   "width:90px;height:25px;box-sizing:border-box;border:0;"
                   "padding:0;margin:0"));
  popup_document.UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  popup_pwd->setAttribute(
      html_names::kStyleAttr,
      AtomicString("display:block;position:absolute;left:30px;top:70px;"
                   "width:90px;height:25px;box-sizing:border-box;border:0;"
                   "padding:0;margin:0"));

  // 1. Default mode updates the popup only to kLayoutClean and maps the
  // re-attached password input accurately via the layout slow path.
  {
    auto options = GetAIPageContentOptionsForTest();
    options->include_passwords_for_redaction = true;
    GetAIPageContent(std::move(options));
    EXPECT_EQ(popup_document.Lifecycle().GetState(),
              DocumentLifecycle::kLayoutClean);
    ASSERT_TRUE(Content()->frame_data->popup);
    EXPECT_TRUE(
        FindNodeByDomNodeId(*Content()->frame_data->popup->root_node, btn_id));
    EXPECT_THAT(Content()->visible_bounding_boxes_for_password_redaction,
                testing::UnorderedElementsAre(gfx::Rect(30, 70, 90, 25)));
  }

  // 2. Actionable mode when popup lifecycle is postponed: opener updates to
  // kPrePaintClean, while popup independently falls back to layout-based
  // geometry for a moved button.
  {
    Element* popup_btn =
        popup_document.getElementById(AtomicString("popup-btn"));
    ASSERT_TRUE(popup_btn);
    popup_btn->setAttribute(
        html_names::kStyleAttr,
        AtomicString("position:absolute;left:40px;top:50px;width:80px;"
                     "height:30px;box-sizing:border-box;border:0;padding:0;"
                     "margin:0"));
    popup_document.View()->UpdateLifecycleToLayoutClean(
        DocumentUpdateReason::kTest);
    DocumentLifecycle::PostponeTransitionScope postpone(
        popup_document.Lifecycle());
    GetAIPageContentWithActionableElements();
    EXPECT_EQ(document.Lifecycle().GetState(),
              DocumentLifecycle::kPrePaintClean);
    EXPECT_EQ(popup_document.Lifecycle().GetState(),
              DocumentLifecycle::kLayoutClean);
    ASSERT_TRUE(Content()->frame_data->popup);
    const auto* btn =
        FindNodeByDomNodeId(*Content()->frame_data->popup->root_node, btn_id);
    ASSERT_TRUE(btn && btn->content_attributes->geometry);
    gfx::Rect expected_rect(40, 50, 80, 30);
    expected_rect.Offset(
        Content()->frame_data->popup->visible_bounding_box.OffsetFromOrigin());
    CheckGeometry(*btn, expected_rect, expected_rect);
  }
}
#endif

TEST_F(AIPageContentAgentTest,
       DefaultModeRedactionGeometryFallsBackOnDirtyPaintProperties) {
  ScopedTestAutofillClient autofill_client(*helper_.LocalMainFrame());
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<style>html,body{margin:0}#scroller{position:absolute;left:20px;"
      "top:30px;width:300px;height:200px;overflow:scroll}#spacer{height:600px}"
      "#otp{position:absolute;left:40px;top:60px;width:100px;height:40px;"
      "box-sizing:border-box;border:0;padding:0;margin:0}</style>"
      "<body><div id='scroller'><div id='spacer'></div><form>"
      "<input id='otp' autocomplete='one-time-code' value='123456'>"
      "</form></div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  ASSERT_TRUE(document);
  document->View()->UpdateAllLifecyclePhasesForTest();

  // 1. Dirty scroll paint properties while Lifecycle() stays at kPaintClean.
  document->getElementById(AtomicString("scroller"))->setScrollTop(50);
  ASSERT_EQ(document->Lifecycle().GetState(), DocumentLifecycle::kPaintClean);
  ASSERT_TRUE(document->GetLayoutView()->DescendantNeedsPaintPropertyUpdate());
  {
    auto options = GetAIPageContentOptionsForTest();
    options->include_otps_for_redaction = true;
    GetAIPageContent(std::move(options));
    const auto* otp = FindNodeBySelector("#otp");
    ASSERT_TRUE(otp && otp->content_attributes->geometry);
    CheckGeometry(*otp, gfx::Rect(60, 40, 100, 40), gfx::Rect(60, 40, 100, 40));
  }

  // 2. Dirty VisualViewport paint properties while LayoutView stays clean.
  VisualViewport& visual_viewport = document->GetPage()->GetVisualViewport();
  ASSERT_TRUE(visual_viewport.IsActiveViewport());
  visual_viewport.SetScaleAndLocation(2.0f, /*is_pinch_gesture_active=*/false,
                                      gfx::PointF(0, 0));
  document->View()->UpdateAllLifecyclePhasesForTest();
  visual_viewport.SetLocation(gfx::PointF(10, 10));
  ASSERT_EQ(document->Lifecycle().GetState(), DocumentLifecycle::kPaintClean);
  ASSERT_FALSE(document->GetLayoutView()->NeedsPaintPropertyUpdate());
  ASSERT_FALSE(document->GetLayoutView()->DescendantNeedsPaintPropertyUpdate());
  ASSERT_TRUE(visual_viewport.NeedsPaintPropertyUpdate());
  {
    auto options = GetAIPageContentOptionsForTest();
    options->include_otps_for_redaction = true;
    GetAIPageContent(std::move(options));
    const auto* otp = FindNodeBySelector("#otp");
    ASSERT_TRUE(otp && otp->content_attributes->geometry);
    CheckGeometry(*otp, gfx::Rect(100, 60, 200, 80),
                  gfx::Rect(100, 60, 200, 80));
  }
}

TEST_F(AIPageContentAgentTest,
       DefaultModeSkipsOffscreenReachabilityForScrollers) {
  // Install a WebAutofillClient so IsAutofillable() returns true and
  // `include_otps_for_redaction` populates geometry on both `<textarea>`
  // scrollers in default mode. Without geometry,
  // AddInteractionDisabledReasons() would not reach IsAnchoredOffscreen() in
  // default mode even without this change.
  ScopedTestAutofillClient autofill_client(*helper_.LocalMainFrame());
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<style>html,body{margin:0}"
      "#offscreen{position:fixed;left:-500px;top:0;width:200px;height:80px;"
      "overflow:scroll}"
      "#modal{position:fixed;left:0;top:0;width:300px;height:200px;"
      "overflow:auto}#spacer{height:1200px}"
      "#modal-notes{width:200px;height:80px;overflow:scroll}</style>"
      "<body><form>"
      "<textarea id='offscreen'>1\n2\n3\n4\n5\n6\n7\n8</textarea>"
      "</form><div id='modal'><div id='spacer'></div><form>"
      "<textarea id='modal-notes'>1\n2\n3\n4\n5\n6\n7\n8</textarea>"
      "</form></div></body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  // Search from Content()->root_node rather than FindNodeBySelector(), whose
  // ContentRootNode() helper assumes a single child under root_node in
  // actionable mode (violated by position: fixed siblings).
  auto find_node =
      [&](const char* selector) -> const mojom::blink::AIPageContentNode* {
    const DOMNodeId id = GetDomNodeIdForSelector(selector);
    if (id == kInvalidDOMNodeId) {
      return nullptr;
    }
    return FindNodeByDomNodeId(*Content()->root_node, id);
  };

  // Default mode skips offscreen reachability, keeping scroller_info even when
  // redaction populates geometry on offscreen textareas.
  {
    auto options = GetAIPageContentOptionsForTest();
    options->include_otps_for_redaction = true;
    GetAIPageContent(std::move(options));

    for (const char* selector : {"#offscreen", "#modal-notes"}) {
      SCOPED_TRACE(selector);
      const auto* textarea = find_node(selector);
      ASSERT_TRUE(textarea && textarea->content_attributes->geometry);
      EXPECT_TRUE(textarea->content_attributes->geometry->visible_bounding_box
                      .IsEmpty());
      EXPECT_FALSE(
          textarea->content_attributes->geometry->outer_bounding_box.IsEmpty());
      EXPECT_FALSE(
          textarea->content_attributes->geometry->outer_bounding_box.Intersects(
              gfx::Rect(kWindowSize)));
      ASSERT_TRUE(textarea->content_attributes->node_interaction_info);
      EXPECT_TRUE(
          textarea->content_attributes->node_interaction_info->scroller_info);
    }
  }

  // Actionable mode still evaluates offscreen reachability and overflow
  // containers: #offscreen drops scroller_info with kVisuallyUnreachable while
  // #modal-notes remains reachable through #modal.
  {
    GetAIPageContentWithActionableElements();

    const auto* offscreen = find_node("#offscreen");
    ASSERT_TRUE(offscreen &&
                offscreen->content_attributes->node_interaction_info);
    EXPECT_FALSE(
        offscreen->content_attributes->node_interaction_info->scroller_info);
    EXPECT_THAT(
        offscreen->content_attributes->node_interaction_info
            ->interaction_disabled_reasons,
        testing::ElementsAre(InteractionDisabledReason::kVisuallyUnreachable));

    const auto* modal_notes = find_node("#modal-notes");
    ASSERT_TRUE(modal_notes &&
                modal_notes->content_attributes->node_interaction_info);
    EXPECT_TRUE(
        modal_notes->content_attributes->node_interaction_info->scroller_info);
    EXPECT_TRUE(modal_notes->content_attributes->node_interaction_info
                    ->interaction_disabled_reasons.empty());
  }
}

TEST_F(AIPageContentAgentTest, RenderedWhitespacePreservationAndCollapsing) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <p id="split"><b>Cat</b>alog of <b>Cat</b>alysts</p>
        <p id="spaced"><span>Hello</span> <span>world</span></p>
        <p id="punct"><span>Hello</span>.</p>
        <div id="unminified">
          <span>Hello</span>
        </div>
        <div id="pre" style="white-space: pre">  foo
  bar</div>
        <div id="normal">  foo
  bar</div>
        <p id="br">Hello<br>world</p>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  // `split`, `spaced`, `punct`, flattened `#unminified` ("Hello"), `#pre`,
  // `#normal`, and `br` (unrendered HTML indentation around `#unminified`
  // is collapsed away).
  ASSERT_EQ(root.children_nodes.size(), 7u);

  // Intra-word inline splits must not introduce spaces between text nodes.
  CheckParagraphNode(*root.children_nodes[0]);
  CheckTextChildren(*root.children_nodes[0],
                    {"Cat", "alog of ", "Cat", "alysts"});

  // Rendered whitespace-only nodes between inline siblings are preserved.
  CheckParagraphNode(*root.children_nodes[1]);
  CheckTextChildren(*root.children_nodes[1], {"Hello", " ", "world"});

  // Adjacent punctuation without intervening space emits no whitespace node.
  CheckParagraphNode(*root.children_nodes[2]);
  CheckTextChildren(*root.children_nodes[2], {"Hello", "."});

  // Unrendered HTML formatting whitespace at block boundaries is collapsed
  // away.
  CheckTextNode(*root.children_nodes[3], "Hello");

  // CSS `white-space: pre` preserves spaces and newlines while `normal`
  // collapses source indentation and newlines.
  CheckTextNode(*root.children_nodes[4], "  foo\n  bar");
  CheckTextNode(*root.children_nodes[5], "foo bar");

  // `<br>` emits an explicit newline text node.
  CheckParagraphNode(*root.children_nodes[6]);
  CheckTextChildren(*root.children_nodes[6], {"Hello", "\n", "world"});
}

TEST_F(AIPageContentAgentTest, RenderedWhitespaceEdgeCases) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <style>
        #inline-fl::first-letter { font-size: 200%; }
        #float-fl::first-letter { float: left; font-size: 200%; }
        #single-fl::first-letter { font-size: 200%; }
        #pseudo-spaces::before { content: "foo   bar"; }
        #pseudo-pre::before { content: "a   b\A c"; white-space: pre; }
        #pseudo-upper::before { content: "ßx"; text-transform: uppercase; }
      </style>
      <body>
        <p id="wbr">https://<wbr>example.com</p>
        <p id="inline-fl">Hello</p>
        <p id="float-fl">World</p>
        <p id="single-fl">H</p>
        <div id="pseudo-spaces"></div>
        <div id="pseudo-pre"></div>
        <div id="pseudo-upper"></div>
        <div id="pre-wrap" style="white-space: pre-wrap">  a  &#10;  b</div>
        <div id="pre-line" style="white-space: pre-line">  a   b
  c</div>
        <div id="pre-ctrl" style="white-space: pre">a&#9;b&#13;&#10;c</div>
        <div id="pre-cr-only" style="white-space: pre">&#13;</div>
        <p id="disp-none"><span>a</span> <span style="display:none">b</span></p>
        <p id="vis-hidden"><span>a</span> <span style="visibility:hidden">b</span></p>
        <table><caption>  Padded
  Foo<wbr>Bar  </caption><tr><td>cell</td></tr></table>
        <table><caption style="content-visibility: hidden">Locked caption</caption><tr><td>y</td></tr></table>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 14u);

  // `<wbr>` must not emit a U+200B zero-width space text node.
  CheckTextChildren(*root.children_nodes[0], {"https://", "example.com"});

  // `::first-letter` must not duplicate the first letter (inline, floating, or
  // single-character).
  CheckTextChildren(*root.children_nodes[1], {"H", "ello"});
  CheckTextChildren(*root.children_nodes[2], {"W", "orld"});
  CheckTextChildren(*root.children_nodes[3], {"H"});

  // CSS generated content preserves exact inline layout collapsing,
  // `white-space: pre`, and variable-length `text-transform`.
  CheckTextNode(*root.children_nodes[4], "foo bar");
  CheckTextNode(*root.children_nodes[5], "a   b\nc");
  CheckTextNode(*root.children_nodes[6], "SSX");

  // `white-space: pre-wrap` and `pre-line`, plus control chars (`\t` and `\n`
  // preserved; unrendered `\r` omitted, so `#pre-cr-only` produces no node).
  CheckTextNode(*root.children_nodes[7], "  a  \n  b");
  EXPECT_TRUE(
      root.children_nodes[7]
          ->content_attributes->text_info->text_style->preserves_whitespace);
  CheckTextNode(*root.children_nodes[8], "a b\nc");
  EXPECT_FALSE(
      root.children_nodes[8]
          ->content_attributes->text_info->text_style->preserves_whitespace);
  CheckTextNode(*root.children_nodes[9], "a\tb\nc");
  EXPECT_TRUE(
      root.children_nodes[9]
          ->content_attributes->text_info->text_style->preserves_whitespace);

  // `display: none` collapses the preceding space, whereas `visibility: hidden`
  // still occupies inline layout so the space is rendered.
  CheckTextChildren(*root.children_nodes[10], {"a"});
  CheckTextChildren(*root.children_nodes[11], {"a", " "});

  // Table captions collapse whitespace and omit `<wbr>` U+200B; display-locked
  // captions do not leak locked caption text.
  const auto& table = *root.children_nodes[12];
  ASSERT_TRUE(table.content_attributes->table_data);
  EXPECT_EQ(table.content_attributes->table_data->table_name, "Padded FooBar");

  const auto& locked_caption_table = *root.children_nodes[13];
  ASSERT_TRUE(locked_caption_table.content_attributes->table_data);
  EXPECT_TRUE(
      locked_caption_table.content_attributes->table_data->table_name.empty());
}

TEST_F(AIPageContentAgentTest, BreakElementEmitsPlainTextWithoutElementData) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <textarea></textarea>
        <textarea>hello&#10;</textarea>
        <div contenteditable="true">Hello<br role="presentation" title="line" aria-hidden="true">World</div>
        <p>A<br id="textarea-placeholder-break">B</p>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent(CreateNodeIdPolicyOptionsForTest(
      /*allowlisted_attribute_types=*/{},
      mojom::blink::AIPageContentMode::kActionableElements));

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 5u);

  // Empty `<textarea>` must not emit its UA-shadow placeholder `<br>` inside
  // the inner editable box.
  const auto& textarea = *root.children_nodes[0];
  EXPECT_EQ(textarea.content_attributes->attribute_type,
            mojom::blink::AIPageContentAttributeType::kFormControl);
  ASSERT_EQ(textarea.children_nodes.size(), 1u);
  CheckContainerNode(*textarea.children_nodes[0]);
  EXPECT_TRUE(textarea.children_nodes[0]->children_nodes.empty());

  CheckTextNode(*root.children_nodes[1], " ");

  // Non-empty `<textarea>` ending in `\n` replaces `\n` with a real `<br>`
  // followed by a trailing UA-shadow placeholder `<br>`; keep the single `\n`
  // and suppress the placeholder.
  const auto& trailing_nl_textarea = *root.children_nodes[2];
  ASSERT_EQ(trailing_nl_textarea.children_nodes.size(), 1u);
  CheckContainerNode(*trailing_nl_textarea.children_nodes[0]);
  CheckTextChildren(*trailing_nl_textarea.children_nodes[0], {"hello", "\n"});

  // `<br>` inside `contenteditable` emits a plain `kText("\n")` node with no
  // element metadata, label, interaction info, or forced `dom_node_id`.
  const auto& editable = *root.children_nodes[3];
  ASSERT_EQ(editable.children_nodes.size(), 3u);
  CheckTextNode(*editable.children_nodes[0], "Hello");
  const auto& br = *editable.children_nodes[1];
  CheckTextNode(br, "\n");
  EXPECT_FALSE(br.content_attributes->node_interaction_info);
  EXPECT_TRUE(br.content_attributes->label.IsNull());
  EXPECT_FALSE(br.content_attributes->aria_role.has_value());
  EXPECT_FALSE(br.content_attributes->is_ad_related);
  EXPECT_FALSE(br.content_attributes->dom_node_id.has_value());
  CheckTextNode(*editable.children_nodes[2], "World");

  // Light-DOM `<br>` reusing the UA placeholder id is still emitted.
  CheckTextChildren(*root.children_nodes[4], {"A", "\n", "B"});
}

TEST_F(AIPageContentAgentTest, PreserveRenderedWhitespaceKillSwitchOff) {
  ScopedAIPageContentPreserveRenderedWhitespaceForTest disable_feature(false);

  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      R"HTML(
      <body>
        <p id="spaced"><span>Hello</span> <span>world</span></p>
        <p id="br">Hello<br>world</p>
        <div>  foo
  bar</div>
        <div style="white-space: pre">  keep</div>
      </body>
      )HTML",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 4u);

  CheckTextChildren(*root.children_nodes[0], {"Hello", "world"});
  CheckTextChildren(*root.children_nodes[1], {"Hello", "world"});
  CheckTextNode(*root.children_nodes[2], "  foo\n  bar");
  CheckTextNode(*root.children_nodes[3], "  keep");
  EXPECT_FALSE(
      root.children_nodes[3]
          ->content_attributes->text_info->text_style->preserves_whitespace);
  EXPECT_FALSE(Content()->emits_rendered_whitespace);
}

TEST_F(AIPageContentAgentTest, SelectionOffsetsMatchCollapsedWhitespace) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='p'>\n  Hello   world  </p>"
      "  <script>"
      "    const text = document.getElementById('p').firstChild;"
      "    const range = document.createRange();"
      "    range.setStart(text, 11);"
      "    range.setEnd(text, 16);"
      "    const sel = window.getSelection();"
      "    sel.removeAllRanges();"
      "    sel.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& root = ContentRootNode();
  ASSERT_EQ(root.children_nodes.size(), 1u);
  const auto& text_node = *root.children_nodes[0]->children_nodes[0];
  CheckTextNode(text_node, "Hello world");

  const auto& selection =
      Content()->frame_data->frame_interaction_info->selection;
  ASSERT_TRUE(selection);
  EXPECT_EQ(selection->selected_text, "world");
  EXPECT_EQ(selection->start_offset, 6);
  EXPECT_EQ(selection->end_offset, 11);
  EXPECT_TRUE(Content()->emits_rendered_whitespace);
}

TEST_F(AIPageContentAgentTest, SelectionOffsetsWithFloatedFirstLetter) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head><style>p::first-letter { float: left; }</style></head>"
      "<body>"
      "  <p id='p'>(1)ab</p>"
      "  <script>"
      "    const text = document.getElementById('p').firstChild;"
      "    const range = document.createRange();"
      "    range.setStart(text, 1);"
      "    range.setEnd(text, 3);"
      "    const sel = window.getSelection();"
      "    sel.removeAllRanges();"
      "    sel.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& selection =
      Content()->frame_data->frame_interaction_info->selection;
  ASSERT_TRUE(selection);
  EXPECT_EQ(selection->start_offset, 0);
  EXPECT_EQ(selection->end_offset, 0);

  // Spanning into the remaining fragment ("(1)a" -> [1, 4)) maps to [0, 1).
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<head><style>p::first-letter { float: left; }</style></head>"
      "<body>"
      "  <p id='p'>(1)ab</p>"
      "  <script>"
      "    const text = document.getElementById('p').firstChild;"
      "    const range = document.createRange();"
      "    range.setStart(text, 1);"
      "    range.setEnd(text, 4);"
      "    const sel = window.getSelection();"
      "    sel.removeAllRanges();"
      "    sel.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& spanning_selection =
      Content()->frame_data->frame_interaction_info->selection;
  ASSERT_TRUE(spanning_selection);
  EXPECT_EQ(spanning_selection->start_offset, 0);
  EXPECT_EQ(spanning_selection->end_offset, 1);
}

TEST_F(AIPageContentAgentTest, SelectionOffsetsWithWbrEndpoint) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <p id='p'>a<wbr id='w'>b</p>"
      "  <script>"
      "    const p = document.getElementById('p');"
      "    const w = document.getElementById('w');"
      "    const range = document.createRange();"
      "    range.setStart(w, 0);"
      "    range.setEnd(p.lastChild, 1);"
      "    const sel = window.getSelection();"
      "    sel.removeAllRanges();"
      "    sel.addRange(range);"
      "  </script>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  GetAIPageContent();

  const auto& selection =
      Content()->frame_data->frame_interaction_info->selection;
  ASSERT_TRUE(selection);
  EXPECT_EQ(selection->start_offset, 0);
  EXPECT_EQ(selection->end_offset, 1);
}

TEST_F(AIPageContentAgentTest, SensitiveValueFilledRedactsFormControls) {
  frame_test_helpers::LoadHTMLString(
      helper_.LocalMainFrame(),
      "<body>"
      "  <form>"
      "    <input id='cc' type='text'>"
      "    <input id='cvc' type='number' aria-valuetext='four-two-four'>"
      "    <textarea id='note'></textarea>"
      "    <select id='exp'>"
      "      <option value='01'>Jan</option>"
      "      <option value='12'>Dec</option>"
      "    </select>"
      "    <input id='pw' type='password'>"
      "    <input id='cb' type='checkbox' checked>"
      "    <input id='cb_empty' type='checkbox' value='' checked>"
      "    <input id='plain' type='text' value='public'>"
      "  </form>"
      "</body>",
      url_test_helpers::ToKURL("http://foobar.com"));

  Document* document = helper_.LocalMainFrame()->GetFrame()->GetDocument();
  auto* cc = To<HTMLInputElement>(document->getElementById(AtomicString("cc")));
  cc->SetAutofillValue("4111111111111111", WebAutofillState::kAutofilled,
                       IsSensitiveAutofillValue(true));

  auto* cvc =
      To<HTMLInputElement>(document->getElementById(AtomicString("cvc")));
  cvc->SetAutofillValue("424", WebAutofillState::kAutofilled,
                        IsSensitiveAutofillValue(true));

  auto* note =
      To<HTMLTextAreaElement>(document->getElementById(AtomicString("note")));
  note->SetAutofillValue("secret note", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));

  auto* exp =
      To<HTMLSelectElement>(document->getElementById(AtomicString("exp")));
  exp->SetAutofillValue("12", WebAutofillState::kAutofilled,
                        IsSensitiveAutofillValue(true));

  auto* pw = To<HTMLInputElement>(document->getElementById(AtomicString("pw")));
  pw->SetAutofillValue("hunter2", WebAutofillState::kAutofilled,
                       IsSensitiveAutofillValue(true));

  auto* cb = To<HTMLInputElement>(document->getElementById(AtomicString("cb")));
  cb->SetSensitiveValueFilled(true);

  auto* cb_empty =
      To<HTMLInputElement>(document->getElementById(AtomicString("cb_empty")));
  cb_empty->SetSensitiveValueFilled(true);

  document->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  auto options = GetAIPageContentOptionsForTest();
  options->include_passwords_for_redaction = false;
  options->include_sensitive_payments_for_redaction = true;
  GetAIPageContent(std::move(options));

  const auto* cc_node = FindNodeBySelector("#cc");
  ASSERT_TRUE(cc_node);
  CheckFormControlNode(*cc_node, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(
      cc_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_TRUE(
      cc_node->content_attributes->form_control_data->field_value.IsNull());

  const auto* cvc_node = FindNodeBySelector("#cvc");
  ASSERT_TRUE(cvc_node);
  CheckFormControlNode(*cvc_node, mojom::blink::FormControlType::kInputNumber);
  EXPECT_EQ(
      cvc_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_TRUE(
      cvc_node->content_attributes->form_control_data->field_value.IsNull());
  ASSERT_TRUE(cvc_node->content_attributes->range_data);
  EXPECT_FALSE(
      cvc_node->content_attributes->range_data->current_value.has_value());

  const auto* note_node = FindNodeBySelector("#note");
  ASSERT_TRUE(note_node);
  CheckFormControlNode(*note_node, mojom::blink::FormControlType::kTextArea);
  EXPECT_EQ(
      note_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_TRUE(
      note_node->content_attributes->form_control_data->field_value.IsNull());

  const auto* exp_node = FindNodeBySelector("#exp");
  ASSERT_TRUE(exp_node);
  CheckFormControlNode(*exp_node, mojom::blink::FormControlType::kSelectOne);
  EXPECT_EQ(
      exp_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_TRUE(
      exp_node->content_attributes->form_control_data->select_options.empty());

  // Native password precedence is preserved over sensitive_value_filled_.
  const auto* pw_node = FindNodeBySelector("#pw");
  ASSERT_TRUE(pw_node);
  CheckFormControlNode(*pw_node, mojom::blink::FormControlType::kInputPassword);
  EXPECT_EQ(pw_node->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword);
  EXPECT_TRUE(
      pw_node->content_attributes->form_control_data->field_value.IsNull());

  // Sensitive checkable inputs redact `is_checked`.
  const auto* cb_node = FindNodeBySelector("#cb");
  ASSERT_TRUE(cb_node);
  CheckFormControlNode(*cb_node, mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_EQ(
      cb_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_FALSE(cb_node->content_attributes->form_control_data->is_checked);

  // Checkable inputs with an explicit empty `value=""` attribute still redact
  // `is_checked` even though `HTMLInputElement` subclasses
  // `TextControlElement`.
  const auto* cb_empty_node = FindNodeBySelector("#cb_empty");
  ASSERT_TRUE(cb_empty_node);
  CheckFormControlNode(*cb_empty_node,
                       mojom::blink::FormControlType::kInputCheckbox);
  EXPECT_EQ(
      cb_empty_node->content_attributes->redaction_decision,
      mojom::AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled);
  EXPECT_FALSE(
      cb_empty_node->content_attributes->form_control_data->is_checked);

  const auto* plain_node = FindNodeBySelector("#plain");
  ASSERT_TRUE(plain_node);
  CheckFormControlNode(*plain_node, mojom::blink::FormControlType::kInputText);
  EXPECT_EQ(plain_node->content_attributes->redaction_decision,
            mojom::AIPageContentRedactionDecision::kNoRedactionNecessary);
  EXPECT_EQ(plain_node->content_attributes->form_control_data->field_value,
            "public");

  // Even when `include_passwords_for_redaction` is false, enabling
  // `include_sensitive_payments_for_redaction` collects bounding boxes for
  // `kRedacted_SensitiveValueFilled` controls (cc, cvc, note, exp, cb,
  // cb_empty).
  EXPECT_EQ(Content()->visible_bounding_boxes_for_password_redaction.size(),
            6u);
}

}  // namespace
}  // namespace blink
