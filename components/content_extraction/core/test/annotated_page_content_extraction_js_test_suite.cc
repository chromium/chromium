// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_extraction/core/test/annotated_page_content_extraction_js_test_suite.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content_extraction::test {
namespace {

namespace proto = ::optimization_guide::proto;

using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kApcTestModulePrefix = "/__apc_test/";

const base::DictValue* GetContentAttributes(const base::DictValue& node) {
  return node.FindDict("contentAttributes");
}

std::optional<int> GetAttributeType(const base::DictValue& node) {
  const base::DictValue* attrs = GetContentAttributes(node);
  return attrs ? attrs->FindInt("attributeType") : std::nullopt;
}

const base::ListValue* GetChildrenNodes(const base::DictValue& node) {
  return node.FindList("childrenNodes");
}

void CollectTextInSubtree(const base::DictValue& node,
                          std::vector<std::string>& out) {
  if (const base::DictValue* attrs = GetContentAttributes(node)) {
    if (std::optional<std::string_view> text =
            attrs->FindStrByDottedPath("textInfo.textContent")) {
      out.emplace_back(*text);
    }
  }
  if (const base::ListValue* children = GetChildrenNodes(node)) {
    for (const base::Value& child : *children) {
      if (child.is_dict()) {
        CollectTextInSubtree(child.GetDict(), out);
      }
    }
  }
}

std::string JoinSubtreeText(const base::DictValue& node) {
  std::vector<std::string> parts;
  CollectTextInSubtree(node, parts);
  return base::JoinString(parts, " ");
}

template <typename Predicate>
void FindAllNodes(const base::DictValue& node,
                  const Predicate& predicate,
                  std::vector<const base::DictValue*>& out) {
  if (predicate(node)) {
    out.push_back(&node);
  }
  if (const base::ListValue* children = GetChildrenNodes(node)) {
    for (const base::Value& child : *children) {
      if (child.is_dict()) {
        FindAllNodes(child.GetDict(), predicate, out);
      }
    }
  }
}

std::vector<const base::DictValue*> FindNodesByType(
    const base::DictValue& root,
    proto::ContentAttributeType attribute_type) {
  std::vector<const base::DictValue*> results;
  FindAllNodes(
      root,
      [attribute_type](const base::DictValue& node) {
        return GetAttributeType(node) == static_cast<int>(attribute_type);
      },
      results);
  return results;
}

const base::DictValue* FindFirstNodeByTypeAndText(
    const base::DictValue& root,
    proto::ContentAttributeType attribute_type,
    std::string_view text_substring) {
  std::vector<const base::DictValue*> nodes =
      FindNodesByType(root, attribute_type);
  for (const base::DictValue* node : nodes) {
    if (JoinSubtreeText(*node).find(text_substring) != std::string::npos) {
      return node;
    }
  }
  return nullptr;
}

std::vector<int> ExtractIntList(const base::ListValue* list) {
  std::vector<int> result;
  if (!list) {
    return result;
  }
  for (const base::Value& item : *list) {
    EXPECT_TRUE(item.is_int());
    if (item.is_int()) {
      result.push_back(item.GetInt());
    }
  }
  return result;
}

void ExpectRectNear(std::string_view label,
                    const base::DictValue* rect,
                    double expected_x,
                    double expected_y,
                    double expected_width,
                    double expected_height,
                    double tolerance = 1.0) {
  SCOPED_TRACE(label);
  if (!rect) {
    ADD_FAILURE() << "Missing rect";
    return;
  }
  std::optional<double> x = rect->FindDouble("x");
  std::optional<double> y = rect->FindDouble("y");
  std::optional<double> width = rect->FindDouble("width");
  std::optional<double> height = rect->FindDouble("height");
  if (!x || !y || !width || !height) {
    ADD_FAILURE() << "Incomplete rect fields";
    return;
  }
  EXPECT_NEAR(*x, expected_x, tolerance);
  EXPECT_NEAR(*y, expected_y, tolerance);
  EXPECT_NEAR(*width, expected_width, tolerance);
  EXPECT_NEAR(*height, expected_height, tolerance);
}

std::string BuildExtractionCall(bool actionable_mode = false,
                                std::string_view delegate_js = "undefined") {
  return base::StringPrintf(
      R"js(
        const api = window.__apcExtractorTest;
        window.__apcTestNonce = (window.__apcTestNonce || 0) + 1;
        const maxDepth = api.MAX_APC_RESPONSE_DEPTH - api.MAX_APC_NODE_DEPTH;
        const result = api.extractAnnotatedPageContent(
            document,
            'test-nonce-' + window.__apcTestNonce,
            0,
            maxDepth,
            %s,
            /*extractPaidContent=*/false,
            /*attemptPaidContentJsonFixing=*/false,
            /*includeSensitivePaymentsForRedaction=*/false,
            /*extractAutofillOtpRedactions=*/false,
            /*extractPasswordScreenshotRedactions=*/false,
            %s);
      )js",
      actionable_mode ? "true" : "false", std::string(delegate_js).c_str());
}

std::string BuildExtractionScript(bool actionable_mode = false,
                                  std::string_view delegate_js = "undefined") {
  return "(() => {\n" + BuildExtractionCall(actionable_mode, delegate_js) +
         "\nreturn JSON.stringify(result);\n})();";
}

base::DictValue ExtractPageContent(
    AnnotatedPageContentExtractionJsTestDriver& driver,
    bool actionable_mode = false,
    std::string_view delegate_js = "undefined") {
  std::string json_str;
  if (testing::AssertionResult eval_result = driver.EvalJsString(
          BuildExtractionScript(actionable_mode, delegate_js), json_str);
      !eval_result) {
    ADD_FAILURE() << "JS extraction failed: " << eval_result.message();
    return base::DictValue();
  }
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(json_str, base::JSON_PARSE_RFC);
  EXPECT_TRUE(parsed.has_value()) << "Invalid APC JSON: " << json_str;
  return parsed.has_value() ? std::move(*parsed) : base::DictValue();
}

std::string ExtractPageContentError(
    AnnotatedPageContentExtractionJsTestDriver& driver,
    bool actionable_mode,
    std::string_view delegate_js) {
  std::string script =
      "(() => {\n  try {\n" +
      BuildExtractionCall(actionable_mode, delegate_js) +
      "\n    return '';\n  } catch (e) {\n    return String(e);\n  }\n})();";
  std::string error_str;
  if (testing::AssertionResult eval_result =
          driver.EvalJsString(script, error_str);
      !eval_result) {
    ADD_FAILURE() << "Failed evaluating error wrapper: "
                  << eval_result.message();
    return "";
  }
  return error_str;
}

std::unique_ptr<net::test_server::HttpResponse> HandleTestServerRequest(
    const std::string& cross_origin_title_url,
    const base::flat_map<std::string, std::string>& module_sources,
    const net::test_server::HttpRequest& request) {
  if (request.relative_url.starts_with(kApcTestModulePrefix)) {
    std::string module_name =
        request.relative_url.substr(kApcTestModulePrefix.size());
    auto it = module_sources.find(module_name);
    if (it != module_sources.end()) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript; charset=utf-8");
      response->set_content(it->second);
      return response;
    }
  }
  if (request.relative_url == "/__test_same_origin_iframes.html") {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content(
        "<!DOCTYPE html><html><body>"
        "<iframe id=\"frame1\" src=\"/title1.html\"></iframe>"
        "<iframe id=\"frame2\" src=\"/title1.html\"></iframe>"
        "</body></html>");
    return response;
  }
  if (request.relative_url == "/__test_cross_origin_iframes.html") {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    std::string escaped_url = base::EscapeForHTML(cross_origin_title_url);
    response->set_content(
        base::StringPrintf("<!DOCTYPE html><html><body>"
                           "<iframe id=\"frame1\" src=\"%s\"></iframe>"
                           "<iframe id=\"frame2\" src=\"%s\"></iframe>"
                           "</body></html>",
                           escaped_url.c_str(), escaped_url.c_str()));
    return response;
  }
  return nullptr;
}

// Verifies basic DOM extraction: headings, paragraphs/text, anchors, images,
// tables (caption, header/body rows, cells), and unique default node IDs.
void RunBasicDomStructure(AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));

  base::DictValue simple_apc = ExtractPageContent(driver);
  const base::DictValue* simple_root = simple_apc.FindDict("rootNode");
  ASSERT_TRUE(simple_root);
  EXPECT_EQ(GetAttributeType(*simple_root),
            static_cast<int>(proto::CONTENT_ATTRIBUTE_ROOT));
  EXPECT_THAT(JoinSubtreeText(*simple_root),
              HasSubstr("Non empty simple page"));
  EXPECT_EQ(simple_apc.FindStrByDottedPath("frameData.title"), "OK");

  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.innerHTML = `
      <h1>Main Heading</h1>
      <p>Intro paragraph text.</p>
      <a href="https://example.com/docs" rel="noopener noreferrer">Read Docs</a>
      <img src="/image.gif" alt="Sample Diagram" width="32" height="24">
      <table>
        <caption>Quarterly Metrics</caption>
        <thead><tr><th>Metric</th><th>Value</th></tr></thead>
        <tbody><tr><td>Latency</td><td>12ms</td></tr></tbody>
      </table>
    `;
  )js"));

  base::DictValue apc = ExtractPageContent(driver);
  const base::DictValue* root = apc.FindDict("rootNode");
  ASSERT_TRUE(root);

  EXPECT_TRUE(FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_HEADING, "Main Heading"));
  EXPECT_TRUE(FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_PARAGRAPH, "Intro paragraph text."));

  const base::DictValue* anchor = FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_ANCHOR, "Read Docs");
  ASSERT_TRUE(anchor);
  const base::DictValue* anchor_data =
      anchor->FindDictByDottedPath("contentAttributes.anchorData");
  ASSERT_TRUE(anchor_data);
  EXPECT_EQ(anchor_data->FindStr("url"), "https://example.com/docs");
  std::vector<int> anchor_rels = ExtractIntList(anchor_data->FindList("rel"));
  EXPECT_THAT(anchor_rels,
              Contains(static_cast<int>(proto::ANCHOR_REL_NO_OPENER)));
  EXPECT_THAT(anchor_rels,
              Contains(static_cast<int>(proto::ANCHOR_REL_NO_REFERRER)));

  std::vector<const base::DictValue*> images =
      FindNodesByType(*root, proto::CONTENT_ATTRIBUTE_IMAGE);
  ASSERT_EQ(images.size(), 1u);
  EXPECT_EQ(images[0]->FindStrByDottedPath(
                "contentAttributes.imageInfo.imageCaption"),
            "Sample Diagram");

  std::vector<const base::DictValue*> tables =
      FindNodesByType(*root, proto::CONTENT_ATTRIBUTE_TABLE);
  ASSERT_EQ(tables.size(), 1u);
  EXPECT_EQ(
      tables[0]->FindStrByDottedPath("contentAttributes.tableData.tableName"),
      "Quarterly Metrics");

  std::vector<const base::DictValue*> rows =
      FindNodesByType(*tables[0], proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(
      rows[0]->FindIntByDottedPath("contentAttributes.tableRowData.rowType"),
      static_cast<int>(proto::TABLE_ROW_TYPE_HEADER));
  EXPECT_EQ(
      rows[1]->FindIntByDottedPath("contentAttributes.tableRowData.rowType"),
      static_cast<int>(proto::TABLE_ROW_TYPE_BODY));

  std::vector<const base::DictValue*> cells =
      FindNodesByType(*tables[0], proto::CONTENT_ATTRIBUTE_TABLE_CELL);
  ASSERT_EQ(cells.size(), 4u);
  EXPECT_THAT(JoinSubtreeText(*cells[0]), HasSubstr("Metric"));
  EXPECT_THAT(JoinSubtreeText(*cells[3]), HasSubstr("12ms"));

  // Verify the default pure-DOM delegate assigns distinct positive node IDs.
  std::set<int> ids;
  std::vector<const base::DictValue*> all_nodes;
  FindAllNodes(*root, [](const base::DictValue&) { return true; }, all_nodes);
  for (const base::DictValue* node : all_nodes) {
    if (std::optional<int> id =
            node->FindIntByDottedPath("contentAttributes.domNodeId")) {
      EXPECT_GT(*id, 0);
      EXPECT_TRUE(ids.insert(*id).second) << "Duplicate domNodeId: " << *id;
    }
  }
  EXPECT_GT(ids.size(), 5u);
}

// Verifies real layout geometry, overflow clipping, and visibility/display
// pruning.
void RunLayoutGeometryVisibilityAndPruning(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));

  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <div id="visible-box"
           style="position: fixed; left: 20px; top: 30px;
                  width: 120px; height: 40px;">
        <button id="fixed-btn"
                style="appearance: none; box-sizing: border-box;
                       display: block; margin: 0; width: 120px; height: 40px;
                       border: 0; padding: 0;">
          Fixed Button
        </button>
      </div>
      <div style="display: none;">
        <p>Display None Hidden Text</p>
      </div>
      <div style="visibility: hidden;">
        <p>Visibility Hidden Pruned Text</p>
      </div>
      <div style="visibility: hidden;">
        <p style="visibility: visible;">Visible Inside Hidden Ancestor</p>
      </div>
      <div style="position: fixed; left: 10px; top: 100px;
                  width: 100px; height: 50px; overflow: hidden;">
        <button id="clipped-btn"
                style="appearance: none; box-sizing: border-box;
                       display: block; margin: 0; position: relative;
                       left: 50px; top: 0; width: 100px; height: 50px;
                       border: 0; padding: 0;">
          Clipped Button
        </button>
      </div>
    `;
  )js"));

  base::DictValue apc = ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* root = apc.FindDict("rootNode");
  ASSERT_TRUE(root);

  std::string all_text = JoinSubtreeText(*root);
  EXPECT_THAT(all_text, HasSubstr("Fixed Button"));
  EXPECT_THAT(all_text, Not(HasSubstr("Display None Hidden Text")));
  EXPECT_THAT(all_text, Not(HasSubstr("Visibility Hidden Pruned Text")));
  EXPECT_THAT(all_text, HasSubstr("Visible Inside Hidden Ancestor"));

  const base::DictValue* fixed_btn = FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Fixed Button");
  ASSERT_TRUE(fixed_btn);
  const base::DictValue* fixed_geom =
      fixed_btn->FindDictByDottedPath("contentAttributes.geometry");
  ASSERT_TRUE(fixed_geom);
  ExpectRectNear("fixed_btn outer", fixed_geom->FindDict("outerBoundingBox"),
                 20, 30, 120, 40);
  ExpectRectNear("fixed_btn visible",
                 fixed_geom->FindDict("visibleBoundingBox"), 20, 30, 120, 40);

  // Child starts at x=60 (10+50), width=100, clipped by parent [10, 110] ->
  // visible width should be 50 while outer width stays 100.
  const base::DictValue* clipped_btn = FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Clipped Button");
  ASSERT_TRUE(clipped_btn);
  const base::DictValue* clipped_geom =
      clipped_btn->FindDictByDottedPath("contentAttributes.geometry");
  ASSERT_TRUE(clipped_geom);
  ExpectRectNear("clipped_btn outer",
                 clipped_geom->FindDict("outerBoundingBox"), 60, 100, 100, 50);
  ExpectRectNear("clipped_btn visible",
                 clipped_geom->FindDict("visibleBoundingBox"), 60, 100, 50, 50);
}

// Verifies actionable mode clickability reasons for built-in controls, ARIA
// attributes, and inline event handler attributes.
void RunActionableModeClickabilityReasons(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(
      driver.GetPrimaryUrl("/clickability_reason.html")));
  base::DictValue click_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* click_root = click_apc.FindDict("rootNode");
  ASSERT_TRUE(click_root);

  const base::DictValue* multi_btn = FindFirstNodeByTypeAndText(
      *click_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
      "Multi-Reason Button");
  ASSERT_TRUE(multi_btn);
  const base::DictValue* interaction_info =
      multi_btn->FindDictByDottedPath("contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(interaction_info);
  std::vector<int> reasons =
      ExtractIntList(interaction_info->FindList("clickabilityReasons"));
  EXPECT_THAT(
      reasons,
      Contains(static_cast<int>(proto::CLICKABILITY_REASON_CLICKABLE_CONTROL)));
  EXPECT_THAT(
      reasons,
      Contains(static_cast<int>(proto::CLICKABILITY_REASON_CURSOR_POINTER)));
  EXPECT_THAT(reasons,
              Contains(static_cast<int>(proto::CLICKABILITY_REASON_ARIA_ROLE)));
  EXPECT_THAT(
      reasons,
      Contains(static_cast<int>(proto::CLICKABILITY_REASON_ARIA_HAS_POPUP)));
  EXPECT_THAT(reasons,
              Contains(static_cast<int>(proto::CLICKABILITY_REASON_TAB_INDEX)));
  EXPECT_THAT(reasons,
              Contains(static_cast<int>(proto::CLICKABILITY_REASON_EDITABLE)));

  // Inline event handler attributes (the TS extractor inspects HTML attributes
  // rather than JS event listeners) produce CLICK_HANDLER and KEY_EVENTS.
  ASSERT_TRUE(driver.ExecJs(R"js(
    const inlineTarget = document.createElement('div');
    inlineTarget.setAttribute('onclick', 'void(0)');
    inlineTarget.setAttribute('onkeydown', 'void(0)');
    inlineTarget.textContent = 'Inline Handler Target';
    document.body.appendChild(inlineTarget);
  )js"));
  base::DictValue inline_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* inline_root = inline_apc.FindDict("rootNode");
  ASSERT_TRUE(inline_root);
  const base::DictValue* inline_node = FindFirstNodeByTypeAndText(
      *inline_root, proto::CONTENT_ATTRIBUTE_CONTAINER,
      "Inline Handler Target");
  ASSERT_TRUE(inline_node);
  std::vector<int> inline_reasons =
      ExtractIntList(inline_node->FindListByDottedPath(
          "contentAttributes.nodeInteractionInfo.clickabilityReasons"));
  EXPECT_THAT(
      inline_reasons,
      Contains(static_cast<int>(proto::CLICKABILITY_REASON_CLICK_HANDLER)));
  EXPECT_THAT(
      inline_reasons,
      Contains(static_cast<int>(proto::CLICKABILITY_REASON_KEY_EVENTS)));
}

// Verifies actionable mode native disabled and aria-disabled detection.
void RunActionableModeDisabledReasons(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(
      driver.NavigateAndInject(driver.GetPrimaryUrl("/disabled_button.html")));
  base::DictValue disabled_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* disabled_root = disabled_apc.FindDict("rootNode");
  ASSERT_TRUE(disabled_root);
  const base::DictValue* disabled_btn = FindFirstNodeByTypeAndText(
      *disabled_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Click Me!");
  ASSERT_TRUE(disabled_btn);
  const base::DictValue* disabled_info = disabled_btn->FindDictByDottedPath(
      "contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(disabled_info);
  EXPECT_EQ(disabled_info->FindBool("isDisabled"), true);
  EXPECT_THAT(
      ExtractIntList(disabled_info->FindList("interactionDisabledReasons")),
      Contains(static_cast<int>(proto::INTERACTION_DISABLED_REASON_DISABLED)));

  ASSERT_TRUE(driver.NavigateAndInject(
      driver.GetPrimaryUrl("/aria_disabled_button.html")));
  base::DictValue aria_disabled_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* aria_disabled_root =
      aria_disabled_apc.FindDict("rootNode");
  ASSERT_TRUE(aria_disabled_root);
  const base::DictValue* aria_disabled_btn = FindFirstNodeByTypeAndText(
      *aria_disabled_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Click Me!");
  ASSERT_TRUE(aria_disabled_btn);
  const base::DictValue* aria_disabled_info =
      aria_disabled_btn->FindDictByDottedPath(
          "contentAttributes.nodeInteractionInfo");
  ASSERT_TRUE(aria_disabled_info);
  EXPECT_EQ(aria_disabled_info->FindBool("isDisabled"), true);
  EXPECT_THAT(ExtractIntList(
                  aria_disabled_info->FindList("interactionDisabledReasons")),
              Contains(static_cast<int>(
                  proto::INTERACTION_DISABLED_REASON_ARIA_DISABLED)));
}

// Verifies z-order occlusion assigns higher documentScopedZOrder to the front
// element even when it precedes the back element in DOM order.
void RunActionableModeZOrderOcclusion(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));
  // Place `front-btn` before `back-btn` in DOM order so baselineZ alone puts
  // `front-btn` behind `back-btn`; only hit-testing via elementsFromPoint() and
  // getNodeId() can reorder `front-btn` above `back-btn`.
  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.innerHTML = `
      <button id="front-btn"
              style="position: fixed; left: 40px; top: 40px;
                     width: 160px; height: 50px; z-index: 10;">
        Front Button
      </button>
      <button id="back-btn"
              style="position: fixed; left: 40px; top: 40px;
                     width: 160px; height: 50px; z-index: 1;">
        Back Button
      </button>
    `;
  )js"));

  base::DictValue occlusion_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* occlusion_root = occlusion_apc.FindDict("rootNode");
  ASSERT_TRUE(occlusion_root);

  const base::DictValue* front_btn = FindFirstNodeByTypeAndText(
      *occlusion_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Button");
  const base::DictValue* back_btn = FindFirstNodeByTypeAndText(
      *occlusion_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Back Button");
  ASSERT_TRUE(front_btn);
  ASSERT_TRUE(back_btn);

  std::optional<int> front_z = front_btn->FindIntByDottedPath(
      "contentAttributes.nodeInteractionInfo.documentScopedZOrder");
  std::optional<int> back_z = back_btn->FindIntByDottedPath(
      "contentAttributes.nodeInteractionInfo.documentScopedZOrder");
  ASSERT_TRUE(front_z.has_value());
  ASSERT_TRUE(back_z.has_value());
  EXPECT_GT(*front_z, *back_z);
}

// Verifies fragmentVisibleBoundingBoxes with and without the
// `isActionableOptimizationEnabled` delegate hook.
void RunActionableOptimizationToggleAndFragmentBoxes(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(
      driver.NavigateAndInject(driver.GetPrimaryUrl("/fragment_boxes.html")));

  std::optional<base::ListValue> unoptimized_fragments;
  std::optional<base::ListValue> optimized_fragments;

  for (bool optimization_enabled : {false, true}) {
    SCOPED_TRACE(optimization_enabled ? "optimization_enabled=true"
                                      : "optimization_enabled=false");
    ASSERT_TRUE(driver.ExecJs("window.__optCalls = 0;"));
    std::string delegate_js = base::StringPrintf(
        "{ isActionableOptimizationEnabled: () => { window.__optCalls++; "
        "return %s; } }",
        optimization_enabled ? "true" : "false");

    base::DictValue apc =
        ExtractPageContent(driver, /*actionable_mode=*/true, delegate_js);
    int call_count = 0;
    ASSERT_TRUE(driver.EvalJsInt("window.__optCalls", call_count));
    EXPECT_GT(call_count, 0);

    const base::DictValue* root = apc.FindDict("rootNode");
    ASSERT_TRUE(root);

    // Block containers never fragment across lines and must not emit
    // fragmentVisibleBoundingBoxes.
    const base::DictValue* section = FindFirstNodeByTypeAndText(
        *root, proto::CONTENT_ATTRIBUTE_CONTAINER, "quick brown fox");
    ASSERT_TRUE(section);
    ASSERT_TRUE(section->FindDictByDottedPath("contentAttributes.geometry"));
    EXPECT_EQ(section->FindListByDottedPath(
                  "contentAttributes.geometry.fragmentVisibleBoundingBoxes"),
              nullptr);

    const base::DictValue* anchor = FindFirstNodeByTypeAndText(
        *root, proto::CONTENT_ATTRIBUTE_ANCHOR, "quick brown fox");
    ASSERT_TRUE(anchor);
    const base::ListValue* fragments = anchor->FindListByDottedPath(
        "contentAttributes.geometry.fragmentVisibleBoundingBoxes");
    ASSERT_TRUE(fragments);
    ASSERT_GE(fragments->size(), 2u);
    for (const base::Value& entry : *fragments) {
      ASSERT_TRUE(entry.is_dict());
      const base::DictValue& frag = entry.GetDict();
      std::optional<double> w = frag.FindDouble("width");
      std::optional<double> h = frag.FindDouble("height");
      ASSERT_TRUE(w.has_value());
      ASSERT_TRUE(h.has_value());
      EXPECT_GT(*w, 0.0);
      EXPECT_GT(*h, 0.0);
    }
    std::optional<double> y0 = (*fragments)[0].GetDict().FindDouble("y");
    std::optional<double> y1 = (*fragments)[1].GetDict().FindDouble("y");
    ASSERT_TRUE(y0.has_value());
    ASSERT_TRUE(y1.has_value());
    EXPECT_GT(*y1, *y0);

    if (optimization_enabled) {
      optimized_fragments = fragments->Clone();
    } else {
      unoptimized_fragments = fragments->Clone();
    }
  }

  ASSERT_TRUE(unoptimized_fragments.has_value());
  ASSERT_TRUE(optimized_fragments.has_value());
  EXPECT_EQ(*unoptimized_fragments, *optimized_fragments);
}

// Verifies that floated, absolute and fixed inline elements trim their
// trailing space, unlike relatively positioned ones.
void RunOutOfFlowInlineWhitespace(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));
  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.innerHTML = `
      <p>a <span style="position: relative">x </span>b</p>
      <p>a <span style="float: left">x </span>b</p>
      <p>a <span style="position: absolute">x </span>b</p>
      <p>a <span style="position: fixed">x </span>b</p>
      <p>a <b style="display: inline; float: right">x </b>b</p>
    `;
  )js"));

  base::DictValue apc = ExtractPageContent(driver);
  const base::DictValue* root = apc.FindDict("rootNode");
  ASSERT_TRUE(root);
  std::vector<const base::DictValue*> paragraphs =
      FindNodesByType(*root, proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_EQ(paragraphs.size(), 5u);

  const std::vector<std::vector<std::string>> expected = {
      {"a ", "x ", "b"},  // relative
      {"a ", "x", "b"},   // float
      {"a ", "x", "b"},   // absolute
      {"a ", "x", "b"},   // fixed (emitted as a container)
      {"a ", "x", "b"},   // explicit `display: inline` with float
  };
  for (size_t i = 0; i < expected.size(); ++i) {
    std::vector<std::string> texts;
    CollectTextInSubtree(*paragraphs[i], texts);
    EXPECT_EQ(texts, expected[i]) << "paragraph " << i;
  }
}

// Verifies extraction pierces open (including nested) Shadow DOM trees while
// leaving closed Shadow DOM inaccessible.
void RunOpenShadowDom(AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));

  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.innerHTML = `
      <p>Light DOM Text</p>
      <div id="open-host"></div>
      <div id="closed-host"></div>
    `;

    const openShadow =
        document.getElementById('open-host').attachShadow({mode: 'open'});
    openShadow.innerHTML = `
      <h2>Open Shadow Heading</h2>
      <div id="nested-host"></div>
    `;

    const nestedShadow =
        openShadow.getElementById('nested-host').attachShadow({mode: 'open'});
    nestedShadow.innerHTML = `<button>Nested Shadow Action</button>`;

    const closedShadow =
        document.getElementById('closed-host').attachShadow({mode: 'closed'});
    closedShadow.innerHTML = `<p>Closed Shadow Secret</p>`;
  )js"));

  base::DictValue apc = ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* root = apc.FindDict("rootNode");
  ASSERT_TRUE(root);

  std::string text = JoinSubtreeText(*root);
  EXPECT_THAT(text, HasSubstr("Light DOM Text"));
  EXPECT_THAT(text, HasSubstr("Open Shadow Heading"));
  EXPECT_THAT(text, HasSubstr("Nested Shadow Action"));
  EXPECT_THAT(text, Not(HasSubstr("Closed Shadow Secret")));

  EXPECT_TRUE(FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_HEADING, "Open Shadow Heading"));
  EXPECT_TRUE(FindFirstNodeByTypeAndText(
      *root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Nested Shadow Action"));
}

// Verifies same-origin recursive extraction, cross-origin iframe isolation,
// default cached remote tokens, and custom remote/local frame delegate hooks.
void RunSameOriginAndCrossOriginIframesAndDelegate(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  // 1. Same-origin iframes (primary server embedding `/title1.html`).
  ASSERT_TRUE(driver.NavigateAndInject(
      driver.GetPrimaryUrl("/__test_same_origin_iframes.html")));

  base::DictValue default_run_1 = ExtractPageContent(driver);
  base::DictValue default_run_2 = ExtractPageContent(driver);
  const base::DictValue* root_1 = default_run_1.FindDict("rootNode");
  const base::DictValue* root_2 = default_run_2.FindDict("rootNode");
  ASSERT_TRUE(root_1);
  ASSERT_TRUE(root_2);

  std::vector<const base::DictValue*> iframes_1 =
      FindNodesByType(*root_1, proto::CONTENT_ATTRIBUTE_IFRAME);
  std::vector<const base::DictValue*> iframes_2 =
      FindNodesByType(*root_2, proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(iframes_1.size(), 2u);
  ASSERT_EQ(iframes_2.size(), 2u);

  std::vector<std::string> default_doc_ids;
  for (size_t i = 0; i < 2; ++i) {
    // Same-origin content is recursively extracted with valid node IDs.
    EXPECT_THAT(JoinSubtreeText(*iframes_1[i]),
                HasSubstr("This page has no title."));
    std::vector<const base::DictValue*> iframe_descendants;
    FindAllNodes(
        *iframes_1[i],
        [](const base::DictValue& node) {
          std::optional<int> id =
              node.FindIntByDottedPath("contentAttributes.domNodeId");
          return id.has_value() && *id > 0;
        },
        iframe_descendants);
    EXPECT_FALSE(iframe_descendants.empty());

    // Same-origin frames are extracted inline so remoteFrameToken is empty
    // (no browser grafting needed), while localFrameData.documentId holds the
    // cached token returned by the delegate.
    EXPECT_EQ(iframes_1[i]->FindStrByDottedPath(
                  "contentAttributes.iframeData.remoteFrameToken.value"),
              "");
    std::optional<std::string_view> doc_id_1 =
        iframes_1[i]->FindStrByDottedPath(
            "contentAttributes.iframeData.content.localFrameData.documentId");
    std::optional<std::string_view> doc_id_2 =
        iframes_2[i]->FindStrByDottedPath(
            "contentAttributes.iframeData.content.localFrameData.documentId");
    ASSERT_TRUE(doc_id_1.has_value());
    ASSERT_TRUE(doc_id_2.has_value());
    EXPECT_FALSE(doc_id_1->empty());
    // Default pure-DOM delegate caches per-iframe tokens across runs.
    EXPECT_EQ(*doc_id_1, *doc_id_2);
    default_doc_ids.emplace_back(*doc_id_1);
  }
  EXPECT_NE(default_doc_ids[0], default_doc_ids[1]);

  // Custom remote-token and local-frame-ID delegates are invoked per iframe.
  base::DictValue custom_same_origin =
      ExtractPageContent(driver,
                         /*actionable_mode=*/false,
                         R"js({
        getRemoteFrameToken: (frame) => 'custom-' + frame.id,
        getLocalFrameId: (win) => 'local-' + win.frameElement.id,
      })js");
  const base::DictValue* custom_root = custom_same_origin.FindDict("rootNode");
  ASSERT_TRUE(custom_root);
  std::vector<const base::DictValue*> custom_iframes =
      FindNodesByType(*custom_root, proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(custom_iframes.size(), 2u);
  EXPECT_EQ(custom_iframes[0]->FindStrByDottedPath(
                "contentAttributes.iframeData.content.localFrameData."
                "documentId"),
            "custom-frame1");
  EXPECT_EQ(custom_iframes[1]->FindStrByDottedPath(
                "contentAttributes.iframeData.content.localFrameData."
                "documentId"),
            "custom-frame2");
  EXPECT_EQ(custom_iframes[0]->FindStrByDottedPath(
                "contentAttributes.iframeData.localFrameToken.value"),
            "local-frame1");
  EXPECT_EQ(custom_iframes[1]->FindStrByDottedPath(
                "contentAttributes.iframeData.localFrameToken.value"),
            "local-frame2");

  // When `getLocalFrameId` returns `undefined`, `localFrameToken` is omitted
  // while same-origin iframe content is still extracted.
  base::DictValue no_local_frame_id_apc = ExtractPageContent(
      driver,
      /*actionable_mode=*/false, "{ getLocalFrameId: () => undefined }");
  const base::DictValue* no_local_frame_root =
      no_local_frame_id_apc.FindDict("rootNode");
  ASSERT_TRUE(no_local_frame_root);
  std::vector<const base::DictValue*> no_local_frame_iframes =
      FindNodesByType(*no_local_frame_root, proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(no_local_frame_iframes.size(), 2u);
  for (const base::DictValue* iframe : no_local_frame_iframes) {
    EXPECT_EQ(iframe->FindByDottedPath(
                  "contentAttributes.iframeData.localFrameToken"),
              nullptr);
    EXPECT_THAT(JoinSubtreeText(*iframe), HasSubstr("This page has no title."));
  }

  // 2. Cross-origin iframes (primary server embedding cross-origin port).
  ASSERT_TRUE(driver.NavigateAndInject(
      driver.GetPrimaryUrl("/__test_cross_origin_iframes.html")));

  std::string cross_origin_check;
  ASSERT_TRUE(driver.EvalJsString(R"js(
    (() => {
      const f1 = document.getElementById('frame1');
      const f2 = document.getElementById('frame2');
      const isCrossOrigin = (f) => {
        if (!f || !f.contentWindow || f.contentDocument !== null) {
          return false;
        }
        try {
          void f.contentWindow.document;
          return false;
        } catch (e) {
          return true;
        }
      };
      if (!f1 || !f2) {
        return 'missing-frame';
      }
      if (!isCrossOrigin(f1) || !isCrossOrigin(f2)) {
        return 'not-cross-origin';
      }
      return f1.src + '|' + f2.src;
    })();
  )js",
                                  cross_origin_check));
  std::string expected_cross_title =
      driver.GetCrossOriginUrl("/title1.html").spec();
  EXPECT_EQ(cross_origin_check,
            expected_cross_title + "|" + expected_cross_title);

  base::DictValue cross_origin_apc = ExtractPageContent(
      driver,
      /*actionable_mode=*/false,
      "{ getRemoteFrameToken: (frame) => 'xorigin-' + frame.id }");
  const base::DictValue* cross_root = cross_origin_apc.FindDict("rootNode");
  ASSERT_TRUE(cross_root);
  std::vector<const base::DictValue*> cross_iframes =
      FindNodesByType(*cross_root, proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(cross_iframes.size(), 2u);

  EXPECT_EQ(cross_iframes[0]->FindStrByDottedPath(
                "contentAttributes.iframeData.remoteFrameToken.value"),
            "xorigin-frame1");
  EXPECT_EQ(cross_iframes[1]->FindStrByDottedPath(
                "contentAttributes.iframeData.remoteFrameToken.value"),
            "xorigin-frame2");
  // Cross-origin frame bodies are inaccessible and must not be extracted.
  const base::ListValue* cross_children_0 = GetChildrenNodes(*cross_iframes[0]);
  const base::ListValue* cross_children_1 = GetChildrenNodes(*cross_iframes[1]);
  ASSERT_TRUE(cross_children_0);
  ASSERT_TRUE(cross_children_1);
  EXPECT_TRUE(cross_children_0->empty());
  EXPECT_TRUE(cross_children_1->empty());
}

// Verifies form controls, select options, standard password redaction, and the
// `hasBeenPassword` delegate hook (plus restoration after the call).
void RunFormControlsAndPasswordRedaction(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(
      driver.NavigateAndInject(driver.GetPrimaryUrl("/redaction.html")));

  ASSERT_TRUE(driver.ExecJs(R"js(
    document.getElementById('username').value = 'alice';
    const form = document.querySelector('form');
    form.insertAdjacentHTML('beforeend', `
      <input type="text" id="formerly-password" name="formerly_pw"
             value="supersecret" required>
      <input type="checkbox" id="remember" name="remember" checked>
      <select id="role" name="role">
        <option value="viewer">Viewer</option>
        <option value="admin" selected>Admin</option>
        <option value="locked" disabled>Locked</option>
      </select>
      <textarea id="bio" name="bio" readonly>Hello bio</textarea>
    `);
  )js"));

  auto find_control_by_name =
      [](const base::DictValue& root,
         std::string_view field_name) -> const base::DictValue* {
    std::vector<const base::DictValue*> controls =
        FindNodesByType(root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
    for (const base::DictValue* control : controls) {
      const base::DictValue* data =
          control->FindDictByDottedPath("contentAttributes.formControlData");
      if (data && data->FindStr("fieldName") == field_name) {
        return data;
      }
    }
    return nullptr;
  };

  // Default extraction (no delegate): `hasBeenPassword` defaults to false.
  base::DictValue default_apc = ExtractPageContent(driver);
  const base::DictValue* default_root = default_apc.FindDict("rootNode");
  ASSERT_TRUE(default_root);

  const base::DictValue* username =
      find_control_by_name(*default_root, "username");
  ASSERT_TRUE(username);
  EXPECT_EQ(username->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_INPUT_TEXT));
  EXPECT_EQ(username->FindStr("fieldValue"), "alice");
  EXPECT_EQ(username->FindInt("redactionDecision"),
            static_cast<int>(proto::REDACTION_DECISION_NO_REDACTION_NECESSARY));

  const base::DictValue* empty_pw =
      find_control_by_name(*default_root, "password1");
  ASSERT_TRUE(empty_pw);
  EXPECT_EQ(empty_pw->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_INPUT_PASSWORD));
  EXPECT_EQ(
      empty_pw->FindInt("redactionDecision"),
      static_cast<int>(proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD));
  EXPECT_EQ(empty_pw->FindStr("fieldValue"), "");

  const base::DictValue* filled_pw =
      find_control_by_name(*default_root, "password2");
  ASSERT_TRUE(filled_pw);
  EXPECT_EQ(filled_pw->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_INPUT_PASSWORD));
  EXPECT_EQ(
      filled_pw->FindInt("redactionDecision"),
      static_cast<int>(proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD));
  EXPECT_EQ(filled_pw->FindStr("fieldValue"), std::nullopt);

  const base::DictValue* formerly_pw_default =
      find_control_by_name(*default_root, "formerly_pw");
  ASSERT_TRUE(formerly_pw_default);
  EXPECT_EQ(formerly_pw_default->FindBool("isRequired"), true);
  EXPECT_EQ(formerly_pw_default->FindInt("redactionDecision"),
            static_cast<int>(proto::REDACTION_DECISION_NO_REDACTION_NECESSARY));
  EXPECT_EQ(formerly_pw_default->FindStr("fieldValue"), "supersecret");

  const base::DictValue* checkbox =
      find_control_by_name(*default_root, "remember");
  ASSERT_TRUE(checkbox);
  EXPECT_EQ(checkbox->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX));
  EXPECT_EQ(checkbox->FindBool("isChecked"), true);

  const base::DictValue* select = find_control_by_name(*default_root, "role");
  ASSERT_TRUE(select);
  EXPECT_EQ(select->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_SELECT_ONE));
  const base::ListValue* options = select->FindList("selectOptions");
  ASSERT_TRUE(options);
  ASSERT_EQ(options->size(), 3u);
  ASSERT_TRUE((*options)[0].is_dict());
  ASSERT_TRUE((*options)[1].is_dict());
  ASSERT_TRUE((*options)[2].is_dict());
  EXPECT_EQ((*options)[0].GetDict().FindStr("value"), "viewer");
  EXPECT_EQ((*options)[0].GetDict().FindBool("isSelected"), false);
  EXPECT_EQ((*options)[0].GetDict().FindBool("disabled"), false);
  EXPECT_EQ((*options)[1].GetDict().FindStr("value"), "admin");
  EXPECT_EQ((*options)[1].GetDict().FindBool("isSelected"), true);
  EXPECT_EQ((*options)[1].GetDict().FindBool("disabled"), false);
  EXPECT_EQ((*options)[2].GetDict().FindStr("value"), "locked");
  EXPECT_EQ((*options)[2].GetDict().FindBool("isSelected"), false);
  EXPECT_EQ((*options)[2].GetDict().FindBool("disabled"), true);

  const base::DictValue* bio = find_control_by_name(*default_root, "bio");
  ASSERT_TRUE(bio);
  EXPECT_EQ(bio->FindInt("formControlType"),
            static_cast<int>(proto::FORM_CONTROL_TYPE_TEXT_AREA));
  EXPECT_EQ(bio->FindBool("isReadonly"), true);
  EXPECT_EQ(bio->FindStr("fieldValue"), "Hello bio");

  // Extraction with `hasBeenPassword` delegate redacts `formerly_pw` while
  // leaving `username` unredacted.
  base::DictValue delegated_apc = ExtractPageContent(
      driver,
      /*actionable_mode=*/false,
      "{ hasBeenPassword: (el) => el.id === 'formerly-password' }");
  const base::DictValue* delegated_root = delegated_apc.FindDict("rootNode");
  ASSERT_TRUE(delegated_root);
  const base::DictValue* username_delegated =
      find_control_by_name(*delegated_root, "username");
  ASSERT_TRUE(username_delegated);
  EXPECT_EQ(username_delegated->FindStr("fieldValue"), "alice");
  const base::DictValue* formerly_pw_redacted =
      find_control_by_name(*delegated_root, "formerly_pw");
  ASSERT_TRUE(formerly_pw_redacted);
  EXPECT_EQ(
      formerly_pw_redacted->FindInt("redactionDecision"),
      static_cast<int>(proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD));
  EXPECT_EQ(formerly_pw_redacted->FindStr("fieldValue"), std::nullopt);

  // Subsequent extraction without a delegate restores default behavior.
  base::DictValue restored_apc = ExtractPageContent(driver);
  const base::DictValue* restored_root = restored_apc.FindDict("rootNode");
  ASSERT_TRUE(restored_root);
  const base::DictValue* formerly_pw_restored =
      find_control_by_name(*restored_root, "formerly_pw");
  ASSERT_TRUE(formerly_pw_restored);
  EXPECT_EQ(formerly_pw_restored->FindInt("redactionDecision"),
            static_cast<int>(proto::REDACTION_DECISION_NO_REDACTION_NECESSARY));
  EXPECT_EQ(formerly_pw_restored->FindStr("fieldValue"), "supersecret");
}

// Verifies AnnotatedPageContentDelegate validation, exception restoration,
// default WeakMap node ID stability + DOM-clobbering resilience, and custom
// `getNodeId`/`getOrCreateNodeId`/`setCrashPhase` delegates with z-order
// hit-testing.
void RunDelegateContractsAndNodeIdLifecycle(
    AnnotatedPageContentExtractionJsTestDriver& driver) {
  ASSERT_TRUE(driver.NavigateAndInject(driver.GetPrimaryUrl("/simple.html")));

  // 1. Partial node-ID delegates and non-function hooks reject immediately.
  std::string missing_create_err = ExtractPageContentError(
      driver, /*actionable_mode=*/false, "{ getNodeId: () => null }");
  EXPECT_FALSE(missing_create_err.empty());
  EXPECT_THAT(missing_create_err,
              HasSubstr("must provide both getNodeId and getOrCreateNodeId"));

  std::string missing_get_err = ExtractPageContentError(
      driver, /*actionable_mode=*/false, "{ getOrCreateNodeId: () => 1 }");
  EXPECT_FALSE(missing_get_err.empty());
  EXPECT_THAT(missing_get_err,
              HasSubstr("must provide both getNodeId and getOrCreateNodeId"));

  std::string invalid_hook_type_err = ExtractPageContentError(
      driver, /*actionable_mode=*/false, "{ hasBeenPassword: true }");
  EXPECT_FALSE(invalid_hook_type_err.empty());
  EXPECT_THAT(invalid_hook_type_err, HasSubstr("TypeError"));

  // 2. A throwing nested call restores the outer `activeDelegate` via
  // try/finally, so outer hooks continue running for subsequent nodes/phases.
  ASSERT_TRUE(driver.ExecJs(R"js(
    document.body.innerHTML = `
      <input type="text" id="probe" value="ok">
      <form id="clobbered">
        <input name="ownerDocument" value="clobbered">
        <input name="nodeType" value="clobbered">
        <button id="front-btn"
                style="position: fixed; left: 40px; top: 40px;
                       width: 160px; height: 50px; z-index: 10;">
          Front Control
        </button>
        <button id="back-btn"
                style="position: fixed; left: 40px; top: 40px;
                       width: 160px; height: 50px; z-index: 1;">
          Back Control
        </button>
      </form>
    `;
    window.__outerIds = new WeakMap();
    window.__nextOuterId = 5000;
    window.__outerCrashPhases = [];
    window.__nestedAttempted = false;
    window.__innerError = '';
  )js"));

  base::DictValue nested_apc =
      ExtractPageContent(driver, /*actionable_mode=*/false,
                         R"js({
        getNodeId: (node) => window.__outerIds.get(node) ?? null,
        getOrCreateNodeId: (node) => {
          if (!window.__outerIds.has(node)) {
            window.__outerIds.set(node, window.__nextOuterId++);
          }
          return window.__outerIds.get(node);
        },
        hasBeenPassword: (input) => {
          if (input.id === 'probe' && !window.__nestedAttempted) {
            window.__nestedAttempted = true;
            const maxDepth =
                window.__apcExtractorTest.MAX_APC_RESPONSE_DEPTH -
                window.__apcExtractorTest.MAX_APC_NODE_DEPTH;
            try {
              window.__apcExtractorTest.extractAnnotatedPageContent(
                  document, 'inner-throw-nonce', 0, maxDepth, false, false,
                  false, false, false, false, {
                    setCrashPhase: () => { throw new Error('delegate-boom'); },
                  });
            } catch (e) {
              window.__innerError = String(e);
            }
          }
          return false;
        },
        setCrashPhase: (phase) => window.__outerCrashPhases.push(phase),
      })js");

  std::string inner_error;
  ASSERT_TRUE(driver.EvalJsString("window.__innerError", inner_error));
  EXPECT_THAT(inner_error, HasSubstr("delegate-boom"));

  std::string outer_crash_phases;
  ASSERT_TRUE(driver.EvalJsString("window.__outerCrashPhases.join(',')",
                                  outer_crash_phases));
  EXPECT_EQ("apc_init,root_setup,tree_walk,page_interaction,frame_data",
            outer_crash_phases);

  const base::DictValue* nested_root = nested_apc.FindDict("rootNode");
  ASSERT_TRUE(nested_root);
  const base::DictValue* front_nested = FindFirstNodeByTypeAndText(
      *nested_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Control");
  ASSERT_TRUE(front_nested);
  std::optional<int> front_nested_id =
      front_nested->FindIntByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(front_nested_id.has_value());
  EXPECT_GE(*front_nested_id, 5000);

  // Prototype-inherited delegate hooks are ignored in favor of pure-DOM
  // defaults.
  ASSERT_TRUE(driver.ExecJs("window.__protoHookCalled = false;"));
  base::DictValue proto_delegate_apc =
      ExtractPageContent(driver, /*actionable_mode=*/false,
                         R"js(Object.create({
        hasBeenPassword: () => {
          window.__protoHookCalled = true;
          return true;
        },
        getNodeId: () => {
          window.__protoHookCalled = true;
          return 99999;
        },
        getOrCreateNodeId: () => {
          window.__protoHookCalled = true;
          return 99999;
        },
        setCrashPhase: () => {
          window.__protoHookCalled = true;
        },
      }))js");
  int proto_hook_called = -1;
  ASSERT_TRUE(
      driver.EvalJsInt("window.__protoHookCalled ? 1 : 0", proto_hook_called));
  EXPECT_EQ(proto_hook_called, 0);
  const base::DictValue* proto_root = proto_delegate_apc.FindDict("rootNode");
  ASSERT_TRUE(proto_root);
  const base::DictValue* front_proto = FindFirstNodeByTypeAndText(
      *proto_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Control");
  ASSERT_TRUE(front_proto);
  std::optional<int> front_proto_id =
      front_proto->FindIntByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(front_proto_id.has_value());
  EXPECT_NE(*front_proto_id, 99999);

  // 3. Default WeakMap IDs stay identical across consecutive extractions even
  // under DOM-clobbering `<input name="ownerDocument">`/`<input
  // name="nodeType">`.
  base::DictValue default_apc_1 =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  base::DictValue default_apc_2 =
      ExtractPageContent(driver, /*actionable_mode=*/true);
  const base::DictValue* default_root_1 = default_apc_1.FindDict("rootNode");
  const base::DictValue* default_root_2 = default_apc_2.FindDict("rootNode");
  ASSERT_TRUE(default_root_1);
  ASSERT_TRUE(default_root_2);

  const base::DictValue* form_default_1 = FindFirstNodeByTypeAndText(
      *default_root_1, proto::CONTENT_ATTRIBUTE_FORM, "Front Control");
  const base::DictValue* form_default_2 = FindFirstNodeByTypeAndText(
      *default_root_2, proto::CONTENT_ATTRIBUTE_FORM, "Front Control");
  ASSERT_TRUE(form_default_1);
  ASSERT_TRUE(form_default_2);
  std::optional<int> form_id_1 =
      form_default_1->FindIntByDottedPath("contentAttributes.domNodeId");
  std::optional<int> form_id_2 =
      form_default_2->FindIntByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(form_id_1.has_value());
  ASSERT_TRUE(form_id_2.has_value());
  EXPECT_EQ(*form_id_1, *form_id_2);

  const base::DictValue* front_default_1 = FindFirstNodeByTypeAndText(
      *default_root_1, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Control");
  const base::DictValue* front_default_2 = FindFirstNodeByTypeAndText(
      *default_root_2, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Control");
  ASSERT_TRUE(front_default_1);
  ASSERT_TRUE(front_default_2);
  std::optional<int> front_id_1 =
      front_default_1->FindIntByDottedPath("contentAttributes.domNodeId");
  std::optional<int> front_id_2 =
      front_default_2->FindIntByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(front_id_1.has_value());
  ASSERT_TRUE(front_id_2.has_value());
  EXPECT_EQ(*front_id_1, *front_id_2);
  EXPECT_NE(*form_id_1, *front_id_1);

  // 4. Custom `getNodeId`/`getOrCreateNodeId`/`setCrashPhase` delegate controls
  // emitted IDs, records top-level crash phases, and preserves z-order
  // occlusion when `front-btn` precedes `back-btn` in DOM.
  ASSERT_TRUE(driver.ExecJs(R"js(
    window.__customIds = new WeakMap();
    window.__nextCustomId = 10000;
    window.__recordedCrashPhases = [];
  )js"));
  std::string custom_id_delegate = R"js({
    getNodeId: (node) => window.__customIds.get(node) ?? null,
    getOrCreateNodeId: (node) => {
      if (!window.__customIds.has(node)) {
        window.__customIds.set(node, window.__nextCustomId++);
      }
      return window.__customIds.get(node);
    },
    setCrashPhase: (phase) => window.__recordedCrashPhases.push(phase),
  })js";

  base::DictValue custom_apc =
      ExtractPageContent(driver, /*actionable_mode=*/true, custom_id_delegate);
  std::string crash_phases;
  ASSERT_TRUE(driver.EvalJsString("window.__recordedCrashPhases.join(',')",
                                  crash_phases));
  EXPECT_EQ("apc_init,root_setup,tree_walk,page_interaction,z_order,frame_data",
            crash_phases);
  const base::DictValue* custom_root = custom_apc.FindDict("rootNode");
  ASSERT_TRUE(custom_root);

  const base::DictValue* front_custom = FindFirstNodeByTypeAndText(
      *custom_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Front Control");
  const base::DictValue* back_custom = FindFirstNodeByTypeAndText(
      *custom_root, proto::CONTENT_ATTRIBUTE_FORM_CONTROL, "Back Control");
  ASSERT_TRUE(front_custom);
  ASSERT_TRUE(back_custom);

  std::optional<int> custom_front_id =
      front_custom->FindIntByDottedPath("contentAttributes.domNodeId");
  std::optional<int> custom_back_id =
      back_custom->FindIntByDottedPath("contentAttributes.domNodeId");
  ASSERT_TRUE(custom_front_id.has_value());
  ASSERT_TRUE(custom_back_id.has_value());
  EXPECT_GE(*custom_front_id, 10000);
  EXPECT_GE(*custom_back_id, 10000);
  EXPECT_NE(*custom_front_id, *custom_back_id);

  std::optional<int> custom_front_z = front_custom->FindIntByDottedPath(
      "contentAttributes.nodeInteractionInfo.documentScopedZOrder");
  std::optional<int> custom_back_z = back_custom->FindIntByDottedPath(
      "contentAttributes.nodeInteractionInfo.documentScopedZOrder");
  ASSERT_TRUE(custom_front_z.has_value());
  ASSERT_TRUE(custom_back_z.has_value());
  EXPECT_GT(*custom_front_z, *custom_back_z);
}

}  // namespace

AnnotatedPageContentExtractionJsTestDriver::
    ~AnnotatedPageContentExtractionJsTestDriver() = default;

AnnotatedPageContentExtractionJsTestServers::
    AnnotatedPageContentExtractionJsTestServers() = default;
AnnotatedPageContentExtractionJsTestServers::
    AnnotatedPageContentExtractionJsTestServers(
        AnnotatedPageContentExtractionJsTestServers&&) = default;
AnnotatedPageContentExtractionJsTestServers&
AnnotatedPageContentExtractionJsTestServers::operator=(
    AnnotatedPageContentExtractionJsTestServers&&) = default;
AnnotatedPageContentExtractionJsTestServers::
    ~AnnotatedPageContentExtractionJsTestServers() = default;

testing::AssertionResult StartAnnotatedPageContentTestServers(
    AnnotatedPageContentExtractionJsTestServers& out_servers) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  static constexpr std::array<std::string_view, 4> kModuleFileNames = {
      "annotated_page_content_extraction.js",
      "annotated_page_content_extraction_test_entry.js",
      "page_content_constants.js",
      "page_content_types.js",
  };
  base::FilePath module_dir =
      base::PathService::CheckedGet(base::DIR_GEN_TEST_DATA_ROOT)
          .Append(FILE_PATH_LITERAL(
              "components/content_extraction/core/tsc/resources"));

  base::flat_map<std::string, std::string> module_sources;
  for (std::string_view file_name : kModuleFileNames) {
    base::FilePath file_path = module_dir.AppendASCII(file_name);
    std::string source;
    if (!base::ReadFileToString(file_path, &source)) {
      return testing::AssertionFailure()
             << "Failed to read compiled APC test module at: " << file_path;
    }
    // Rewrite src-root `//components/content_extraction/core/resources/`
    // module specifiers to the test server's same-origin ES module prefix.
    base::ReplaceSubstringsAfterOffset(
        &source, 0, "//components/content_extraction/core/resources/",
        kApcTestModulePrefix);
    module_sources.emplace(std::string(file_name), std::move(source));
  }

  static constexpr base::FilePath::CharType kTestDataDir[] =
      FILE_PATH_LITERAL("components/test/data/optimization_guide");

  auto cross_origin_server = std::make_unique<net::EmbeddedTestServer>(
      net::EmbeddedTestServer::TYPE_HTTP);
  cross_origin_server->AddDefaultHandlers(base::FilePath(kTestDataDir));
  if (!cross_origin_server->Start()) {
    return testing::AssertionFailure()
           << "Failed to start cross-origin HTTP test server";
  }

  std::string cross_origin_title_url =
      cross_origin_server->GetURL("/title1.html").spec();

  auto primary_server = std::make_unique<net::EmbeddedTestServer>(
      net::EmbeddedTestServer::TYPE_HTTP);
  primary_server->RegisterRequestHandler(
      base::BindRepeating(&HandleTestServerRequest, cross_origin_title_url,
                          std::move(module_sources)));
  primary_server->AddDefaultHandlers(base::FilePath(kTestDataDir));
  if (!primary_server->Start()) {
    return testing::AssertionFailure()
           << "Failed to start primary HTTP test server";
  }

  out_servers.primary_server = std::move(primary_server);
  out_servers.cross_origin_server = std::move(cross_origin_server);
  return testing::AssertionSuccess();
}

std::vector<AnnotatedPageContentExtractionJsTestCase>
GetAnnotatedPageContentExtractionJsTestCases() {
  return {
      {"BasicDomStructure", &RunBasicDomStructure},
      {"LayoutGeometryVisibilityAndPruning",
       &RunLayoutGeometryVisibilityAndPruning},
      {"ActionableModeClickabilityReasons",
       &RunActionableModeClickabilityReasons},
      {"ActionableModeDisabledReasons", &RunActionableModeDisabledReasons},
      {"ActionableModeZOrderOcclusion", &RunActionableModeZOrderOcclusion},
      {"ActionableOptimizationToggleAndFragmentBoxes",
       &RunActionableOptimizationToggleAndFragmentBoxes},
      {"OpenShadowDom", &RunOpenShadowDom},
      {"OutOfFlowInlineWhitespace", &RunOutOfFlowInlineWhitespace},
      {"SameOriginAndCrossOriginIframesAndDelegate",
       &RunSameOriginAndCrossOriginIframesAndDelegate},
      {"FormControlsAndPasswordRedaction",
       &RunFormControlsAndPasswordRedaction},
      {"DelegateContractsAndNodeIdLifecycle",
       &RunDelegateContractsAndNodeIdLifecycle},
  };
}

std::string AnnotatedPageContentExtractionJsTestCaseName(
    const testing::TestParamInfo<AnnotatedPageContentExtractionJsTestCase>&
        info) {
  return std::string(info.param.name);
}

}  // namespace content_extraction::test
