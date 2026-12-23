// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/content/browser/page_content_proto_provider.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/optimization_guide/content/browser/mock_media_transcript_provider.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/content/browser/page_content_test_utils.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/media_start_stop_observer.h"
#include "content/public/test/popup_test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/shell/common/shell_switches.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/media_session/public/cpp/test/mock_media_session.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "ui/display/display_switches.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace optimization_guide {

namespace {

using ::testing::IsEmpty;

// Allow 1px differences from rounding.
#define EXPECT_ALMOST_EQ(a, b) EXPECT_LE(abs(a - b), 1);

base::FilePath GetTestDataDir() {
  return base::FilePath(
      FILE_PATH_LITERAL("components/test/data/optimization_guide"));
}

void AssertIsTextNode(const optimization_guide::proto::ContentNode& text_node,
                      std::string text) {
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(), text);
}

void AssertHasText(const optimization_guide::proto::ContentNode& node,
                   std::string text) {
  EXPECT_EQ(node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  EXPECT_EQ(node.children_nodes().size(), 1);
  const auto& text_node = node.children_nodes().at(0);
  AssertIsTextNode(text_node, text);
}

const optimization_guide::proto::ContentNode* FindFirstInteractiveNode(
    const optimization_guide::proto::ContentNode& root) {
  std::vector<const optimization_guide::proto::ContentNode*> stack;
  stack.push_back(&root);
  while (!stack.empty()) {
    const auto* current = stack.back();
    stack.pop_back();
    if (current->content_attributes().has_interaction_info()) {
      return current;
    }
    for (const auto& child : current->children_nodes()) {
      stack.push_back(&child);
    }
  }
  return nullptr;
}

bool SubtreeContainsTextSubstring(
    const optimization_guide::proto::ContentNode& node,
    const std::string& substring) {
  // Match against serialized text nodes so callers can find the owning APC
  // node without depending on the exact child layout.
  if (node.content_attributes().has_text_data() &&
      node.content_attributes().text_data().text_content().find(substring) !=
          std::string::npos) {
    return true;
  }

  for (const auto& child : node.children_nodes()) {
    if (SubtreeContainsTextSubstring(child, substring)) {
      return true;
    }
  }
  return false;
}

const optimization_guide::proto::ContentNode*
FindFirstNodeWithAttributeTypeAndTextSubstring(
    const optimization_guide::proto::ContentNode& root,
    optimization_guide::proto::ContentAttributeType attribute_type,
    const std::string& substring) {
  std::vector<const optimization_guide::proto::ContentNode*> stack;
  stack.push_back(&root);
  while (!stack.empty()) {
    const auto* current = stack.back();
    stack.pop_back();
    // Match the APC node by role first, then use descendant text to identify
    // the specific control under test.
    if (current->content_attributes().attribute_type() == attribute_type &&
        SubtreeContainsTextSubstring(*current, substring)) {
      return current;
    }
    for (const auto& child : current->children_nodes()) {
      stack.push_back(&child);
    }
  }
  return nullptr;
}

// This helper is only used by popup opener tests, and those tests are not
// built on Android, Mac, or iOS. Keep the helper under the same guard to
// avoid unused-function build failures on those bots.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_IOS)
const optimization_guide::proto::ContentNode* FindFirstNodeWithDomNodeId(
    const optimization_guide::proto::ContentNode& root,
    int64_t dom_node_id) {
  std::vector<const optimization_guide::proto::ContentNode*> stack;
  stack.push_back(&root);
  while (!stack.empty()) {
    const auto* current = stack.back();
    stack.pop_back();
    if (current->content_attributes().has_common_ancestor_dom_node_id() &&
        current->content_attributes().common_ancestor_dom_node_id() ==
            dom_node_id) {
      return current;
    }
    for (const auto& child : current->children_nodes()) {
      stack.push_back(&child);
    }
  }
  return nullptr;
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_IOS)

void AssertRectsEqual(const optimization_guide::proto::BoundingRect& proto_rect,
                      gfx::Rect rect) {
  EXPECT_EQ(proto_rect.width(), rect.width());
  EXPECT_EQ(proto_rect.height(), rect.height());
  EXPECT_EQ(proto_rect.x(), rect.x());
  EXPECT_EQ(proto_rect.y(), rect.y());
}

void AssertSizesEqual(const optimization_guide::proto::BoundingSize& proto_size,
                      gfx::Size size) {
  EXPECT_EQ(proto_size.width(), size.width());
  EXPECT_EQ(proto_size.height(), size.height());
}

void AssertRectsEqual(const optimization_guide::proto::BoundingRect& a,
                      const optimization_guide::proto::BoundingRect& b) {
  EXPECT_EQ(a.width(), b.width());
  EXPECT_EQ(a.height(), b.height());
  EXPECT_EQ(a.x(), b.x());
  EXPECT_EQ(a.y(), b.y());
}

void AssertValidOrigin(
    const optimization_guide::proto::SecurityOrigin& proto_origin,
    const url::Origin& expected) {
  EXPECT_EQ(proto_origin.opaque(), expected.opaque());

  if (expected.opaque()) {
    EXPECT_EQ(proto_origin.value(), expected.GetNonceForTesting()->ToString());
  } else {
    url::Origin actual = url::Origin::Create(GURL(proto_origin.value()));
    EXPECT_TRUE(actual.IsSameOriginWith(expected))
        << "actual: " << actual << ", expected: " << expected;
  }
}

blink::mojom::AIPageContentOptionsPtr GetAIPageContentOptions() {
  return DefaultAIPageContentOptions(/*on_critical_path =*/true);
}

blink::mojom::AIPageContentOptionsPtr GetActionableAIPageContentOptions(
    bool include_same_site_only = false) {
  auto request = ActionableAIPageContentOptions(
      /*on_critical_path =*/true);
  request->include_same_site_only = include_same_site_only;
  return request;
}

// Helpers for selective node-id policy tests. These keep request setup
// consistent and make each test body focus on assertions.
void SetNodeIdAllowlistForTest(
    blink::mojom::AIPageContentOptions& request,
    std::initializer_list<blink::mojom::AIPageContentAttributeType>
        allowlisted_attribute_types) {
  // Keep options setup centralized so policy tests read as intent.
  // `emplace()` means policy mode is requested for this test.
  request.node_id_allowlist.emplace();
  for (const auto attribute_type : allowlisted_attribute_types) {
    request.node_id_allowlist->push_back(attribute_type);
  }
}

blink::mojom::AIPageContentOptionsPtr
CreateDefaultNodeIdAllowlistPolicyOptionsForTest(
    std::initializer_list<blink::mojom::AIPageContentAttributeType>
        allowlisted_attribute_types = {}) {
  auto request = GetAIPageContentOptions();
  SetNodeIdAllowlistForTest(*request, allowlisted_attribute_types);
  return request;
}

blink::mojom::AIPageContentOptionsPtr
CreateActionableNodeIdAllowlistPolicyOptionsForTest(
    std::initializer_list<blink::mojom::AIPageContentAttributeType>
        allowlisted_attribute_types = {}) {
  auto request = GetActionableAIPageContentOptions();
  SetNodeIdAllowlistForTest(*request, allowlisted_attribute_types);
  return request;
}

// Given the root node for a Document, provides the body node which actually has
// the document's content.
const optimization_guide::proto::ContentNode&
ContentRootNodeForFrameActionableMode(
    const optimization_guide::proto::ContentNode& root) {
  EXPECT_EQ(root.children_nodes().size(), 1);
  const auto& html = root.children_nodes().at(0);

  EXPECT_EQ(html.children_nodes().size(), 1);
  const auto& body = html.children_nodes().at(0);

  return body;
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_FUCHSIA)
// Helper function to generate a click on the given RenderWidgetHost. The
// mouse event is forwarded directly to the RenderWidgetHost without any
// hit-testing.
void SimulateMouseClickAt(content::RenderWidgetHost* rwh, gfx::PointF point) {
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kLeft;
  mouse_event.SetPositionInWidget(point.x(), point.y());
  rwh->ForwardMouseEvent(mouse_event);
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) &&
        // !BUILDFLAG(IS_FUCHSIA)

class PageContentProtoProviderBrowserTest : public content::ContentBrowserTest {
 public:
  PageContentProtoProviderBrowserTest() = default;

  PageContentProtoProviderBrowserTest(
      const PageContentProtoProviderBrowserTest&) = delete;
  PageContentProtoProviderBrowserTest& operator=(
      const PageContentProtoProviderBrowserTest&) = delete;

  ~PageContentProtoProviderBrowserTest() override = default;

  content::WebContents* web_contents() { return shell()->web_contents(); }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");

    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->AddDefaultHandlers(GetTestDataDir());
    https_server_->SetCertHostnames({"a.com", "b.com", "c.com"});
    content::SetupCrossSiteRedirector(https_server_.get());

    ASSERT_TRUE(https_server_->Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    content::ContentBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "1.0");

    // Expose window.internals.setIsAdFrame for testing frame ad tagging.
    command_line->AppendSwitch(switches::kExposeInternalsForTesting);
  }

  void SetPageContent(base::OnceClosure quit_closure,
                      AIPageContentResultOrError page_content) {
    page_content_ = std::move(page_content);
    std::move(quit_closure).Run();
  }
  bool has_page_content() const { return page_content_->has_value(); }

  const proto::AnnotatedPageContent& page_content() {
    return page_content_->value().proto;
  }
  const blink::mojom::PageMetadata& metadata() {
    return *page_content_->value().metadata;
  }
  const base::flat_map<std::string, content::WeakDocumentPtr>&
  document_identifiers() {
    return page_content_->value().document_identifiers;
  }
  const DocumentIdentifierToScriptTools& script_tool_ids() {
    return page_content_->value().script_tool_ids;
  }

  // If `quit_closure` is null, will block until the load is complete.
  void LoadData(
      blink::mojom::AIPageContentOptionsPtr request = GetAIPageContentOptions(),
      base::OnceClosure quit_closure = base::OnceClosure()) {
    bool should_wait_for_page_content = quit_closure.is_null();
    base::RunLoop run_loop;
    GetAIPageContent(
        web_contents(), std::move(request),
        base::BindOnce(
            &PageContentProtoProviderBrowserTest::SetPageContent,
            base::Unretained(this),
            quit_closure ? std::move(quit_closure) : run_loop.QuitClosure()));
    if (should_wait_for_page_content) {
      run_loop.Run();
      CHECK(page_content_);
    }
  }

  void LoadPage(GURL url,
                blink::mojom::AIPageContentOptionsPtr options =
                    GetAIPageContentOptions()) {
    content::NavigateToURLBlockUntilNavigationsComplete(web_contents(), url, 1);

    {
      base::test::TestFuture<bool> future;
      web_contents()
          ->GetPrimaryMainFrame()
          ->GetRenderWidgetHost()
          ->InsertVisualStateCallback(future.GetCallback());
      ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
    }

    if (options) {
      LoadData(std::move(options));
    }
  }

  void SelectTextInBody(content::RenderFrameHost* rfh) {
    const std::string kSelectText =
        "window.getSelection().selectAllChildren(document.body);";
    ASSERT_TRUE(content::ExecJs(rfh, kSelectText));
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  const optimization_guide::proto::ContentNode& ActionableContentRootNode() {
    return ContentRootNodeForFrameActionableMode(page_content().root_node());
  }

 private:
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  std::optional<AIPageContentResultOrError> page_content_;
  blink::mojom::PageMetadataPtr metadata_;
  base::flat_map<std::string, content::WeakDocumentPtr> document_identifiers_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, BasicDefault) {
  LoadPage(https_server()->GetURL("/simple.html"));

  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  AssertHasText(page_content().root_node(), "Non empty simple page");
  EXPECT_FALSE(
      page_content().root_node().content_attributes().has_interaction_info());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, BasicActionable) {
  const gfx::Size window_bounds(web_contents()->GetSize());
  LoadPage(https_server()->GetURL("/simple.html"),
           GetActionableAIPageContentOptions());

  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(page_content().mode(),
            optimization_guide::proto::
                ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  const auto& root_node = ActionableContentRootNode();
  EXPECT_EQ(root_node.children_nodes().size(), 1);
  AssertIsTextNode(root_node.children_nodes()[0], "Non empty simple page");

  const auto& root_geometry = root_node.content_attributes().geometry();
  EXPECT_EQ(root_geometry.outer_bounding_box().x(), 0);
  EXPECT_EQ(root_geometry.outer_bounding_box().y(), 0);
  EXPECT_EQ(root_geometry.outer_bounding_box().width(), window_bounds.width());
  EXPECT_EQ(root_geometry.outer_bounding_box().height(),
            window_bounds.height());

  EXPECT_EQ(root_geometry.visible_bounding_box().x(), 0);
  EXPECT_EQ(root_geometry.visible_bounding_box().y(), 0);
  EXPECT_EQ(root_geometry.visible_bounding_box().width(),
            window_bounds.width());
  EXPECT_EQ(root_geometry.visible_bounding_box().height(),
            window_bounds.height());

  EXPECT_EQ(page_content().viewport_geometry().x(), 0);
  EXPECT_EQ(page_content().viewport_geometry().y(), 0);
  EXPECT_EQ(page_content().viewport_geometry().width(), window_bounds.width());
  EXPECT_EQ(page_content().viewport_geometry().height(),
            window_bounds.height());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, Selection) {
  LoadPage(https_server()->GetURL("/simple.html"), nullptr);
  SelectTextInBody(web_contents()->GetPrimaryMainFrame());
  LoadData();

  const auto& selection =
      page_content().main_frame_data().frame_interaction_info().selection();
  EXPECT_NE(selection.start_node_id(), 0);
  EXPECT_NE(selection.end_node_id(), 0);
  EXPECT_EQ(selection.selected_text(), "Non empty simple page");
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       NodeIdAllowlist_DefaultModeUsesTypePolicy) {
  // Keep the page shape minimal so assertions are about policy behavior, not
  // unrelated content extraction detail.
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = '<p id=\"p\">Policy paragraph</p>';"));

  auto request = CreateDefaultNodeIdAllowlistPolicyOptionsForTest(
      {blink::mojom::AIPageContentAttributeType::kParagraph});
  LoadData(std::move(request));

  const auto* paragraph = FindFirstNodeWithAttributeType(
      page_content().root_node(),
      optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_TRUE(paragraph);
  ASSERT_TRUE(
      paragraph->content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_GT(paragraph->content_attributes().common_ancestor_dom_node_id(), 0);

  ASSERT_EQ(paragraph->children_nodes().size(), 1);
  const auto& text = paragraph->children_nodes().at(0);
  EXPECT_EQ(text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_FALSE(text.content_attributes().has_common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(
    PageContentProtoProviderBrowserTest,
    NodeIdAllowlist_UnsetOptionsPreserveLegacyDefaultEmission) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = '<p id=\"p\">Policy paragraph</p>';"));

  auto request = GetAIPageContentOptions();
  // Keep options unset on purpose to verify legacy behavior.
  LoadData(std::move(request));

  const auto* paragraph = FindFirstNodeWithAttributeType(
      page_content().root_node(),
      optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_TRUE(paragraph);
  ASSERT_TRUE(
      paragraph->content_attributes().has_common_ancestor_dom_node_id());

  ASSERT_EQ(paragraph->children_nodes().size(), 1);
  const auto& text = paragraph->children_nodes().at(0);
  EXPECT_EQ(text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_TRUE(text.content_attributes().has_common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       NodeIdAllowlist_ActionableNodesRemainIdBacked) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = '<button id=\"b\">Action</button>';"));

  auto request = CreateActionableNodeIdAllowlistPolicyOptionsForTest();
  LoadData(std::move(request));

  const auto* interactive =
      FindFirstInteractiveNode(ActionableContentRootNode());
  ASSERT_TRUE(interactive);
  ASSERT_TRUE(
      interactive->content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_GT(interactive->content_attributes().common_ancestor_dom_node_id(), 0);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       RelativePathOnIframe) {
  LoadPage(https_server()->GetURL("a.com", "/relative_path.html"));

  const auto& main_frame_origin =
      page_content().main_frame_data().security_origin();
  const auto& iframe_origin = page_content()
                                  .root_node()
                                  .children_nodes()[0]
                                  .content_attributes()
                                  .iframe_data()
                                  .frame_data()
                                  .security_origin();
  AssertValidOrigin(
      main_frame_origin,
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(main_frame_origin.opaque(), iframe_origin.opaque());
  EXPECT_EQ(main_frame_origin.value(), iframe_origin.value());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, ScrollerInfo) {
  const gfx::Size window_bounds(web_contents()->GetSize());

  LoadPage(https_server()->GetURL("a.com", "/scroller.html"));

  const auto& root = page_content().root_node();
  EXPECT_TRUE(root.content_attributes().has_interaction_info());
  EXPECT_TRUE(root.content_attributes().interaction_info().has_scroller_info());

  const auto& root_scroller =
      root.content_attributes().interaction_info().scroller_info();
  AssertSizesEqual(
      root_scroller.scrolling_bounds(),
      gfx::Size(window_bounds.width() + 50, window_bounds.height() + 30));
  AssertRectsEqual(root_scroller.visible_area(), gfx::Rect(window_bounds));

  ASSERT_EQ(root.children_nodes().size(), 1);
  const auto& child = root.children_nodes().at(0);
  EXPECT_TRUE(child.content_attributes().has_interaction_info());
  EXPECT_TRUE(
      child.content_attributes().interaction_info().has_scroller_info());

  const auto& sub_scroller =
      child.content_attributes().interaction_info().scroller_info();
  AssertSizesEqual(
      sub_scroller.scrolling_bounds(),
      gfx::Size(2 * window_bounds.width(), 3 * window_bounds.height()));
  AssertRectsEqual(
      sub_scroller.visible_area(),
      gfx::Rect(200, 100, window_bounds.width(), window_bounds.height()));

  EXPECT_TRUE(sub_scroller.user_scrollable_horizontal());
  EXPECT_TRUE(sub_scroller.user_scrollable_vertical());
}

class PageContentProtoProviderBrowserTestActionableElements
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderBrowserTestActionableElements()
      : features_(features::kAnnotatedPageContentWithActionableElements) {}

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestActionableElements,
                       AIPageContent) {
  LoadPage(https_server()->GetURL("/actionable_elements.html"));
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& child = page_content().root_node().children_nodes().at(0);
  EXPECT_TRUE(child.content_attributes().has_interaction_info());
  EXPECT_FALSE(child.content_attributes().interaction_info().is_disabled());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, ForLabel) {
  LoadPage(https_server()->GetURL("/for_label.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 3);

  const auto& input = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(input.content_attributes().has_interaction_info());
  EXPECT_THAT(
      input.content_attributes().interaction_info().clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));

  AssertIsTextNode(ActionableContentRootNode().children_nodes()[1], " ");

  const auto& label = ActionableContentRootNode().children_nodes()[2];
  EXPECT_EQ(label.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  ASSERT_TRUE(label.content_attributes().has_interaction_info());
  EXPECT_TRUE(label.content_attributes()
                  .interaction_info()
                  .clickability_reasons()
                  .empty());
  EXPECT_EQ(label.content_attributes().label_for_dom_node_id(),
            input.content_attributes().common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       GeometryIncludesCssPosition) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = "
      "'<button id=\"fixed\" "
      "style=\"position: fixed; top: 0; left: 0\">Action</button>';"));

  // Actionable mode populates geometry for interactive elements.
  LoadData(GetActionableAIPageContentOptions());

  const auto* button = FindFirstNodeWithAttributeType(
      page_content().root_node(), proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  ASSERT_TRUE(button);
  ASSERT_TRUE(button->content_attributes().has_geometry());
  // The browser-visible proto should preserve the renderer's computed value.
  EXPECT_EQ(button->content_attributes().geometry().css_position(),
            proto::CSS_POSITION_FIXED);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       FrameDefaultLineHeight) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(web_contents()->GetPrimaryMainFrame(),
                              "document.documentElement.style.cssText = "
                              "'font-size: 10px; line-height: 26px';"));

  // Load through the browser provider so the test covers renderer extraction,
  // Mojo transport, and Mojo-to-proto conversion together.
  LoadData();

  // This exact CSS value should survive the full frame-data provider path.
  EXPECT_EQ(page_content().main_frame_data().default_line_height_px(), 26);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       ClickabilityReason) {
  LoadPage(https_server()->GetURL("/clickability_reason.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  const auto& button_node = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(button_node.content_attributes().has_interaction_info());
  EXPECT_THAT(
      button_node.content_attributes()
          .interaction_info()
          .clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL,
          optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER,
          optimization_guide::proto::CLICKABILITY_REASON_MOUSE_OVER,
          optimization_guide::proto::CLICKABILITY_REASON_MOUSE_CLICK,
          optimization_guide::proto::CLICKABILITY_REASON_KEY_EVENTS,
          optimization_guide::proto::CLICKABILITY_REASON_EDITABLE,
          optimization_guide::proto::CLICKABILITY_REASON_CURSOR_POINTER,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_ROLE,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP,
          optimization_guide::proto::CLICKABILITY_REASON_TAB_INDEX,
          optimization_guide::proto::CLICKABILITY_REASON_HOVER_PSEUDO_CLASS));

  const auto& expanded = ActionableContentRootNode().children_nodes()[1];
  ASSERT_TRUE(expanded.content_attributes().has_interaction_info());
  EXPECT_THAT(
      expanded.content_attributes().interaction_info().clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_TRUE));

  const auto& collapsed = ActionableContentRootNode().children_nodes()[2];
  ASSERT_TRUE(collapsed.content_attributes().has_interaction_info());
  EXPECT_THAT(
      collapsed.content_attributes().interaction_info().clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_FALSE));

  const auto& toggled = ActionableContentRootNode().children_nodes()[3];
  ASSERT_TRUE(toggled.content_attributes().has_interaction_info());
  EXPECT_THAT(
      toggled.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_TOGGLE));

  const auto& selectable = ActionableContentRootNode().children_nodes()[4];
  ASSERT_TRUE(selectable.content_attributes().has_interaction_info());
  EXPECT_THAT(
      selectable.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_SELECTABLE));

  // aria-checked should also be treated as a toggle signal so we cover both
  // toggle-related ARIA attributes.
  ASSERT_EQ(ActionableContentRootNode().children_nodes().size(), 10u);
  const auto& aria_checked = ActionableContentRootNode().children_nodes()[5];
  ASSERT_TRUE(aria_checked.content_attributes().has_interaction_info());
  EXPECT_THAT(aria_checked.content_attributes()
                  .interaction_info()
                  .clickability_reasons(),
              testing::Contains(
                  optimization_guide::proto::CLICKABILITY_REASON_ARIA_TOGGLE));
  const auto& focusable_only = ActionableContentRootNode().children_nodes()[6];
  ASSERT_TRUE(focusable_only.content_attributes().has_interaction_info());
  EXPECT_TRUE(
      focusable_only.content_attributes().interaction_info().is_focusable());
  EXPECT_FALSE(
      focusable_only.content_attributes().interaction_info().is_tabbable());

  const auto& tabbable = ActionableContentRootNode().children_nodes()[7];
  ASSERT_TRUE(tabbable.content_attributes().has_interaction_info());
  EXPECT_TRUE(tabbable.content_attributes().interaction_info().is_focusable());
  EXPECT_TRUE(tabbable.content_attributes().interaction_info().is_tabbable());

  const auto& activedescendant =
      ActionableContentRootNode().children_nodes()[8];
  ASSERT_TRUE(activedescendant.content_attributes().has_interaction_info());
  EXPECT_TRUE(activedescendant.content_attributes()
                  .interaction_info()
                  .has_aria_activedescendant());

  const auto& split_action = ActionableContentRootNode().children_nodes()[9];
  ASSERT_TRUE(split_action.content_attributes().has_interaction_info());
  ASSERT_EQ(split_action.content_attributes()
                .interaction_info()
                .aria_action_target_node_ids_size(),
            1);
  const auto& close_action = split_action.children_nodes()[1];
  EXPECT_EQ(split_action.content_attributes()
                .interaction_info()
                .aria_action_target_node_ids(0),
            close_action.content_attributes().common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       LabelNotActionable) {
  LoadPage(https_server()->GetURL("/label_not_actionable.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 3);

  const auto& input = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(input.content_attributes().has_interaction_info());
  EXPECT_THAT(
      input.content_attributes().interaction_info().clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));

  AssertIsTextNode(ActionableContentRootNode().children_nodes()[1], " ");

  const auto& label = ActionableContentRootNode().children_nodes()[2];
  EXPECT_EQ(label.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  ASSERT_TRUE(label.content_attributes().has_interaction_info());
  const auto& label_interaction = label.content_attributes().interaction_info();
  EXPECT_TRUE(label_interaction.clickability_reasons().empty());
  EXPECT_FALSE(label_interaction.is_disabled());
  EXPECT_THAT(label_interaction.interaction_disabled_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::
                      INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE));
  EXPECT_EQ(label.content_attributes().label_for_dom_node_id(),
            input.content_attributes().common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, AriaRole) {
  LoadPage(https_server()->GetURL("/aria_role.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 1);
  const auto& button = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(button.content_attributes().has_interaction_info());
  EXPECT_THAT(
      button.content_attributes().interaction_info().clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_ROLE));
  EXPECT_EQ(button.content_attributes().aria_role(),
            optimization_guide::proto::AXRole::AX_ROLE_BUTTON);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, ZOrder) {
  LoadPage(https_server()->GetURL("/simple.html"),
           GetActionableAIPageContentOptions());

  EXPECT_EQ(page_content()
                .root_node()
                .content_attributes()
                .interaction_info()
                .document_scoped_z_order(),
            1);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AnchoredOffscreenFixedPopupLosesInteractionInfo) {
  // The page models a fixed bottom popup that stays rendered below the
  // viewport until another control changes state.
  LoadPage(https_server()->GetURL("/anchored_offscreen_fixed_popup.html"),
           nullptr);

  LoadData(GetActionableAIPageContentOptions());

  const auto& root = ActionableContentRootNode();
  const auto* trigger = FindFirstNodeWithAttributeTypeAndTextSubstring(
      root, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
      "Choose size");
  ASSERT_TRUE(trigger);
  ASSERT_TRUE(trigger->content_attributes().has_interaction_info());

  const auto* size_option = FindFirstNodeWithAttributeTypeAndTextSubstring(
      root, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
      "Size 6.5");
  ASSERT_TRUE(size_option);

  // The hidden option still exists in the DOM, but APC should stop presenting
  // it as directly actionable because scrolling cannot bring it on screen.
  const auto& option_geometry = size_option->content_attributes().geometry();
  // The popup can start exactly at the bottom edge of the viewport and still
  // be offscreen because there is no overlap with the viewport rect.
  EXPECT_GE(option_geometry.outer_bounding_box().y(),
            page_content().viewport_geometry().height());
  ASSERT_TRUE(size_option->content_attributes().has_interaction_info());
  const auto& option_interaction =
      size_option->content_attributes().interaction_info();
  EXPECT_TRUE(option_interaction.clickability_reasons().empty());
  EXPECT_THAT(option_interaction.interaction_disabled_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::
                      INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AnchoredOffscreenAbsolutePopupLosesInteractionInfo) {
  // The page models an absolute popup parked at left: -9999px where it cannot
  // be reached by scrolling.
  LoadPage(https_server()->GetURL("/anchored_offscreen_absolute_popup.html"),
           nullptr);

  LoadData(GetActionableAIPageContentOptions());

  const auto& root = ActionableContentRootNode();
  const auto* trigger = FindFirstNodeWithAttributeTypeAndTextSubstring(
      root, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
      "Choose size");
  ASSERT_TRUE(trigger);
  ASSERT_TRUE(trigger->content_attributes().has_interaction_info());

  const auto* size_option = FindFirstNodeWithAttributeTypeAndTextSubstring(
      root, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
      "Size 6.5");
  ASSERT_TRUE(size_option);

  // The hidden option still exists in the DOM, but APC should stop presenting
  // it as directly actionable because scrolling cannot bring it on screen.
  const auto& option_geometry = size_option->content_attributes().geometry();
  EXPECT_LT(option_geometry.outer_bounding_box().x(), 0);
  ASSERT_TRUE(size_option->content_attributes().has_interaction_info());
  const auto& option_interaction =
      size_option->content_attributes().interaction_info();
  EXPECT_TRUE(option_interaction.clickability_reasons().empty());
  EXPECT_THAT(option_interaction.interaction_disabled_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::
                      INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentNoGeometry) {
  LoadPage(https_server()->GetURL("/simple.html"), nullptr);

  auto request = blink::mojom::AIPageContentOptions::New();
  LoadData(std::move(request));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  AssertHasText(page_content().root_node(), "Non empty simple page");
  EXPECT_FALSE(page_content().root_node().content_attributes().has_geometry());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentNoCriticalPath) {
  LoadPage(https_server()->GetURL("/simple.html"), nullptr);

  auto request = blink::mojom::AIPageContentOptions::New();
  request->on_critical_path = false;
  LoadData(std::move(request));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  AssertHasText(page_content().root_node(), "Non empty simple page");
  EXPECT_FALSE(page_content().root_node().content_attributes().has_geometry());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentImageDataURL) {
  LoadPage(https_server()->GetURL("a.com", "/data_image.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& image_node = page_content().root_node().children_nodes().at(0);

  ASSERT_TRUE(image_node.content_attributes().has_image_data());
  const auto& image_data = image_node.content_attributes().image_data();
  EXPECT_TRUE(image_data.security_origin().opaque());
  EXPECT_FALSE(image_data.security_origin().value().empty());
  EXPECT_TRUE(image_data.url().empty());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, SVG) {
  LoadPage(https_server()->GetURL("/svg.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& svg = page_content().root_node().children_nodes().at(0);
  ASSERT_TRUE(svg.content_attributes().has_svg_root_data());
  EXPECT_EQ(svg.content_attributes().svg_root_data().inner_text(),
            "Hello SVG Text!");
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, Canvas) {
  LoadPage(https_server()->GetURL("/canvas.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& canvas = page_content().root_node().children_nodes().at(0);
  ASSERT_TRUE(canvas.content_attributes().has_canvas_data());
  EXPECT_EQ(canvas.content_attributes().canvas_data().layout_width(), 200);
  EXPECT_EQ(canvas.content_attributes().canvas_data().layout_height(), 300);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, Video) {
  LoadPage(https_server()->GetURL("/video.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& video_node = page_content().root_node().children_nodes().at(0);
  ASSERT_TRUE(video_node.content_attributes().has_video_data());
  EXPECT_EQ(video_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_VIDEO);

  GURL video_url = https_server()->GetURL("/video.mp4");
  EXPECT_EQ(video_node.content_attributes().video_data().url(),
            video_url.spec());
  AssertValidOrigin(
      video_node.content_attributes().video_data().security_origin(),
      url::Origin::Create(video_url));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, MathML) {
  LoadPage(https_server()->GetURL("/mathml.html"));

  // The visibility:hidden formula in mathml.html is omitted.
  ASSERT_EQ(page_content().root_node().children_nodes_size(), 4);

  // 1. MathML formula (fraction)
  const auto& math_node = page_content().root_node().children_nodes(0);
  ASSERT_TRUE(math_node.content_attributes().has_math_data());
  EXPECT_EQ(math_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_MATH);
  EXPECT_EQ(math_node.content_attributes().math_data().stripped_mathml(),
            "<math><mfrac><mrow><mi>x</mi></mrow><mrow><mi>y</mi><mo>+</mo><mn>"
            "1</mn></mrow></mfrac></math>");
  EXPECT_TRUE(math_node.content_attributes().math_data().is_block());

  // Descendant text nodes are still emitted as children for backward
  // compatibility.
  ASSERT_EQ(math_node.children_nodes_size(), 4);
  const auto& frac_child0 = math_node.children_nodes(0);
  EXPECT_EQ(frac_child0.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(frac_child0.content_attributes().text_data().text_content(),
            "\xf0\x9d\x91\xa5");  // Mathematical italic small x (U+1D465)

  const auto& frac_child1 = math_node.children_nodes(1);
  EXPECT_EQ(frac_child1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(frac_child1.content_attributes().text_data().text_content(),
            "\xf0\x9d\x91\xa6");  // Mathematical italic small y (U+1D466)

  const auto& frac_child2 = math_node.children_nodes(2);
  EXPECT_EQ(frac_child2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(frac_child2.content_attributes().text_data().text_content(), "+");

  const auto& frac_child3 = math_node.children_nodes(3);
  EXPECT_EQ(frac_child3.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(frac_child3.content_attributes().text_data().text_content(), "1");

  // 2. Standalone MathML Matrix
  const auto& matrix_math = page_content().root_node().children_nodes(1);
  ASSERT_TRUE(matrix_math.content_attributes().has_math_data());
  EXPECT_EQ(matrix_math.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_MATH);
  EXPECT_EQ(matrix_math.content_attributes().math_data().stripped_mathml(),
            "<math><mtable><mtr><mtd><mn>1</mn></mtd></mtr></mtable></math>");
  EXPECT_FALSE(matrix_math.content_attributes().math_data().is_block());

  // Descendant <mtable>/<mtr>/<mtd> elements also extract as standard table
  // nodes.
  ASSERT_EQ(matrix_math.children_nodes_size(), 1);
  const auto& matrix_table = matrix_math.children_nodes(0);
  EXPECT_EQ(matrix_table.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);
  ASSERT_EQ(matrix_table.children_nodes_size(), 1);

  const auto& matrix_row = matrix_table.children_nodes(0);
  EXPECT_EQ(matrix_row.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  ASSERT_EQ(matrix_row.children_nodes_size(), 1);

  const auto& matrix_cell = matrix_row.children_nodes(0);
  EXPECT_EQ(matrix_cell.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_CELL);
  ASSERT_EQ(matrix_cell.children_nodes_size(), 1);

  const auto& matrix_text = matrix_cell.children_nodes(0);
  EXPECT_EQ(matrix_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(matrix_text.content_attributes().text_data().text_content(), "1");

  AssertIsTextNode(page_content().root_node().children_nodes(2), " ");

  // 3. Formula wrapped in an anchor
  const auto& anchor_node = page_content().root_node().children_nodes(3);
  EXPECT_EQ(anchor_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  EXPECT_EQ(anchor_node.content_attributes().anchor_data().url(),
            "https://example.com/equation");
  ASSERT_EQ(anchor_node.children_nodes_size(), 2);

  const auto& linked_math = anchor_node.children_nodes(0);
  ASSERT_TRUE(linked_math.content_attributes().has_math_data());
  EXPECT_EQ(linked_math.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_MATH);
  EXPECT_EQ(linked_math.content_attributes().math_data().stripped_mathml(),
            "<math><mrow><mi>z</mi><mo>=</mo><mn>0</mn></mrow></math>");
  EXPECT_FALSE(linked_math.content_attributes().math_data().is_block());

  ASSERT_EQ(linked_math.children_nodes_size(), 3);
  const auto& linked_child0 = linked_math.children_nodes(0);
  EXPECT_EQ(linked_child0.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(linked_child0.content_attributes().text_data().text_content(),
            "\xf0\x9d\x91\xa7");  // Mathematical italic small z (U+1D467)

  const auto& linked_child1 = linked_math.children_nodes(1);
  EXPECT_EQ(linked_child1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(linked_child1.content_attributes().text_data().text_content(), "=");

  const auto& linked_child2 = linked_math.children_nodes(2);
  EXPECT_EQ(linked_child2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(linked_child2.content_attributes().text_data().text_content(), "0");

  // The following `<math style="visibility: hidden">` in `mathml.html` still
  // participates in inline layout, so Blink preserves the trailing space inside
  // the anchor.
  AssertIsTextNode(anchor_node.children_nodes(1), " ");
}

namespace {

std::string GetFilePathWithHostAndPortReplacement(
    const std::string& original_file_path,
    const net::HostPortPair& host_port_pair) {
  base::StringPairs replacement_text;
  replacement_text.push_back(
      make_pair("REPLACE_WITH_HOST_AND_PORT", host_port_pair.ToString()));
  return net::test_server::GetFilePathWithReplacements(original_file_path,
                                                       replacement_text);
}

}  // namespace

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentCrossOriginImage) {
  GURL cross_origin_url = https_server()->GetURL("b.com", "/");
  // Add a "replace_text=" query param that the test server will use to replace
  // the string "REPLACE_WITH_HOST_AND_PORT" in the destination page.
  net::HostPortPair host_port_pair =
      net::HostPortPair::FromURL(cross_origin_url);
  std::string replacement_path = GetFilePathWithHostAndPortReplacement(
      "/cross_origin_image.html", host_port_pair);

  LoadPage(https_server()->GetURL("a.com", replacement_path));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& image_node = page_content().root_node().children_nodes().at(0);

  ASSERT_TRUE(image_node.content_attributes().has_image_data());
  const auto& image_data = image_node.content_attributes().image_data();
  AssertValidOrigin(image_data.security_origin(),
                    url::Origin::Create(cross_origin_url));
  EXPECT_EQ(image_data.url(),
            https_server()->GetURL("b.com", "/image.gif").spec());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentImageWithAboutBlank) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      https_server()->GetURL("a.com", "/cross_origin_image.html")));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const img = document.getElementById('image');"
                              "img.src = 'about:blank';"));

  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  LoadData();

  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& image_node = page_content().root_node().children_nodes().at(0);

  ASSERT_TRUE(image_node.content_attributes().has_image_data());
  const auto& image_data = image_node.content_attributes().image_data();
  AssertValidOrigin(image_data.security_origin(),
                    url::Origin::Create(https_server()->GetURL("a.com", "/")));
  EXPECT_EQ(image_data.url(), "about:blank");
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentVideoWithAboutBlank) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), https_server()->GetURL("a.com", "/video.html")));

  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const video = document.querySelector('video');"
                              "video.src = 'about:blank';"));

  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  LoadData();

  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& video_node = page_content().root_node().children_nodes().at(0);

  ASSERT_TRUE(video_node.content_attributes().has_video_data());
  const auto& video_data = video_node.content_attributes().video_data();
  EXPECT_EQ(video_data.url(), "about:blank");
  AssertValidOrigin(video_data.security_origin(),
                    url::Origin::Create(https_server()->GetURL("a.com", "/")));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentSandboxedIframe) {
  LoadPage(https_server()->GetURL("a.com", "/paragraph_iframe_sandbox.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& iframe = page_content().root_node().children_nodes()[0];
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_data = iframe.content_attributes().iframe_data();
  AssertValidOrigin(iframe_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(iframe.content_attributes().is_ad_related());

  EXPECT_EQ(iframe.children_nodes().size(), 1);
}

// TODO(crbug.com/447642858): An end-to-end ad tagging test that uses the
// subresource filter should be added.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentAdIframe) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_ad.html"));

  // Mark the iframe as an ad frame.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
                          const iframe = document.getElementById('iframe1');
                          window.internals.setIsAdFrame(iframe.contentDocument);
                        )"));
  LoadData();

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& iframe = page_content().root_node().children_nodes()[0];
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_data = iframe.content_attributes().iframe_data();
  AssertValidOrigin(iframe_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_TRUE(iframe.content_attributes().is_ad_related());

  EXPECT_EQ(iframe.children_nodes().size(), 1);
}

// TODO(crbug.com/447642858): An end-to-end ad tagging test that uses the
// subresource filter should be added.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentAdIframeExcluded) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_ad.html"));

  // Mark the iframe as an ad frame.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
                          const iframe = document.getElementById('iframe1');
                          window.internals.setIsAdFrame(iframe.contentDocument);
                        )"));

  // Pre-check: Verify that without exclusion, the iframe content is included.
  LoadData(GetAIPageContentOptions());
  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1u);

  auto options = GetAIPageContentOptions();
  options->non_salient_content_config =
      blink::mojom::NonSalientContentConfig::New();
  options->non_salient_content_config->exclude_ad_related = true;

  LoadData(std::move(options));
  EXPECT_THAT(page_content().root_node().children_nodes(), IsEmpty());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentIframeDataURL) {
  LoadPage(https_server()->GetURL("a.com", "/paragraph_iframe_data_url.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);

  const auto& iframe = page_content().root_node().children_nodes()[0];
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_data = iframe.content_attributes().iframe_data();
  AssertValidOrigin(iframe_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(iframe.content_attributes().is_ad_related());

  EXPECT_EQ(iframe.children_nodes().size(), 1);
}

class PageContentProtoProviderBrowserTestSiteIsolation
    : public PageContentProtoProviderBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  bool EnableCrossSiteFrames() const { return GetParam(); }

  std::string QueryParam() const {
    return EnableCrossSiteFrames() ? "?domain=/cross-site/b.com/" : "";
  }
};

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestSiteIsolation,
                       LatencyMetrics) {
  base::HistogramTester tester;

  LoadPage(https_server()->GetURL(
      "a.com",
      base::StringPrintf("/paragraph_iframe_partially_offscreen.html%s",
                         QueryParam())));
  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1);
  content::FetchHistogramsFromChildProcesses();

  constexpr char kMainFrame[] =
      "OptimizationGuide.AIPageContent.RendererLatency.MainFrame";
  constexpr char kMainFrameSchedulingDelay[] =
      "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
      "Critical.MainFrame";
  constexpr char kRemoteSubframe[] =
      "OptimizationGuide.AIPageContent.RendererLatency.RemoteSubFrame";
  constexpr char kRemoteSubframeSchedulingDelay[] =
      "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
      "Critical.RemoteSubFrame";
  constexpr char kTotal[] = "OptimizationGuide.AIPageContent.TotalLatency";

  tester.ExpectTotalCount(kMainFrame, 1);
  tester.ExpectTotalCount(kMainFrameSchedulingDelay, 1);
  tester.ExpectTotalCount(kTotal, 1);

#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/384585933): Enable this assert on Android.
  if (EnableCrossSiteFrames()) {
    return;
  }
#endif
  tester.ExpectTotalCount(kRemoteSubframe, EnableCrossSiteFrames() ? 1 : 0);
  tester.ExpectTotalCount(kRemoteSubframeSchedulingDelay,
                          EnableCrossSiteFrames() ? 1 : 0);
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestSiteIsolation,
                       LatencyMetricsNotOnCriticalPath) {
  base::HistogramTester tester;

  LoadPage(https_server()->GetURL(
               "a.com", base::StringPrintf(
                            "/paragraph_iframe_partially_offscreen.html%s",
                            QueryParam())),
           nullptr);

  auto request = optimization_guide::DefaultAIPageContentOptions(
      /*on_critical_path =*/false);
  LoadData(std::move(request));
  content::FetchHistogramsFromChildProcesses();

  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1);

  constexpr char kMainFrame[] =
      "OptimizationGuide.AIPageContent.RendererLatency.MainFrame";
  constexpr char kMainFrameSchedulingDelay[] =
      "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
      "NonCritical.MainFrame";
  constexpr char kRemoteSubframe[] =
      "OptimizationGuide.AIPageContent.RendererLatency.RemoteSubFrame";
  constexpr char kRemoteSubframeSchedulingDelay[] =
      "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
      "Critical.RemoteSubFrame";
  constexpr char kRemoteSubframeSchedulingDelayNonCritical[] =
      "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
      "NonCritical.RemoteSubFrame";
  constexpr char kTotal[] = "OptimizationGuide.AIPageContent.TotalLatency";

  tester.ExpectTotalCount(kMainFrame, 1);
  tester.ExpectTotalCount(kMainFrameSchedulingDelay, 1);
  tester.ExpectTotalCount(kTotal, 1);

#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/384585933): Enable this assert on Android.
  if (EnableCrossSiteFrames()) {
    return;
  }
#endif
  // TODO(crbug.com/389737599): We should have a metric for subframes once they
  // can use off critical path scheduling.
  tester.ExpectTotalCount(kRemoteSubframeSchedulingDelayNonCritical, 0);
  tester.ExpectTotalCount(kRemoteSubframe, EnableCrossSiteFrames() ? 1 : 0);
  tester.ExpectTotalCount(kRemoteSubframeSchedulingDelay,
                          EnableCrossSiteFrames() ? 1 : 0);
}

// Ensure that clip from an ancestor frame is included in visible rect
// computation.
IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestSiteIsolation,
                       AIPageContentIframePartiallyOffscreen) {
  LoadPage(https_server()->GetURL(
               "a.com", base::StringPrintf(
                            "/paragraph_iframe_partially_offscreen.html%s",
                            QueryParam())),
           GetActionableAIPageContentOptions());

  const auto& root_node = ActionableContentRootNode();
  ASSERT_EQ(root_node.children_nodes().size(), 1);

  const auto& iframe = root_node.children_nodes()[0];
  ASSERT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  ASSERT_EQ(iframe.children_nodes().size(), 1);
  const auto& iframe_root =
      ContentRootNodeForFrameActionableMode(iframe.children_nodes()[0]);

  ASSERT_EQ(iframe_root.children_nodes().size(), 1);
  const auto& p = iframe_root.children_nodes()[0];
  EXPECT_EQ(p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  EXPECT_EQ(p.content_attributes().annotated_roles().size(), 0);
  const auto& geometry = p.content_attributes().geometry();
  AssertRectsEqual(geometry.outer_bounding_box(),
                   gfx::Rect(-20, -10, 100, 200));
  AssertRectsEqual(geometry.visible_bounding_box(), gfx::Rect(0, 0, 80, 190));
}

// Ensure that clip from an ancestor frame's root scroller are included in
// visible rect computation.
IN_PROC_BROWSER_TEST_P(
    PageContentProtoProviderBrowserTestSiteIsolation,
    AIPageContentIframePartiallyOffscreenAncestorRootScroller) {
  LoadPage(
      https_server()->GetURL(
          "a.com", base::StringPrintf(
                       "/paragraph_iframe_partially_scrolled_offscreen.html%s",
                       QueryParam())),
      GetActionableAIPageContentOptions());

  const auto& root_node = ActionableContentRootNode();
  ASSERT_EQ(root_node.children_nodes().size(), 2);

  const auto& iframe = root_node.children_nodes()[0];
  ASSERT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  ASSERT_EQ(iframe.children_nodes().size(), 1);
  const auto& iframe_root =
      ContentRootNodeForFrameActionableMode(iframe.children_nodes()[0]);

  const auto& p = iframe_root.children_nodes()[0];
  EXPECT_EQ(p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  EXPECT_EQ(p.content_attributes().annotated_roles().size(), 0);

// TODO(khushalsagar): This is an existing bug where the scroll offset of the
// root scroller in the ancestor remote frame is not applied.
#if !BUILDFLAG(IS_ANDROID)
  const auto& geometry = p.content_attributes().geometry();
  AssertRectsEqual(geometry.outer_bounding_box(),
                   gfx::Rect(-20, -10, 100, 200));
  AssertRectsEqual(geometry.visible_bounding_box(), gfx::Rect(0, 0, 80, 190));
#endif
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestSiteIsolation,
                       Selection) {
  LoadPage(https_server()->GetURL(
               "a.com", base::StringPrintf(
                            "/paragraph_iframe_partially_offscreen.html%s",
                            QueryParam())),
           nullptr);

  SelectTextInBody(ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0));
  LoadData();

  const auto& iframe = page_content().root_node().children_nodes()[0];
  const auto& selection = iframe.content_attributes()
                              .iframe_data()
                              .frame_data()
                              .frame_interaction_info()
                              .selection();
  EXPECT_NE(selection.start_node_id(), 0);
  EXPECT_NE(selection.end_node_id(), 0);
  EXPECT_EQ(selection.selected_text(), "text");
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestSiteIsolation,
                       Focus) {
  LoadPage(https_server()->GetURL(
               "a.com", base::StringPrintf(
                            "/paragraph_iframe_partially_offscreen.html%s",
                            QueryParam())),
           nullptr);

  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHost* sub_rfh = content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(sub_rfh);

  // Paragraphs are not focusable by default, so we set tabIndex.
  ASSERT_TRUE(content::ExecJs(sub_rfh,
                              "const p = document.querySelector('p');"
                              "p.tabIndex = 0;"
                              "p.focus();"));

  LoadData();

  const auto& root_node = page_content().root_node();
  ASSERT_GE(root_node.children_nodes().size(), 1u);
  const auto& iframe_node = root_node.children_nodes()[0];
  ASSERT_EQ(iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  const auto& iframe_data =
      iframe_node.content_attributes().iframe_data().frame_data();

  const auto& page_interaction_info = page_content().page_interaction_info();
  ASSERT_TRUE(page_interaction_info.has_focused_frame());
  EXPECT_EQ(page_interaction_info.focused_frame().serialized_token(),
            iframe_data.document_identifier().serialized_token());

  const auto& frame_interaction_info = iframe_data.frame_interaction_info();
  const auto& iframe_root = iframe_node.children_nodes()[0];
  EXPECT_EQ(frame_interaction_info.focused_node_id(),
            iframe_root.children_nodes()[0]
                .content_attributes()
                .common_ancestor_dom_node_id());
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoProviderBrowserTestSiteIsolation,
                         testing::Bool());

class PageContentProtoProviderBrowserTestMultiProcess
    : public PageContentProtoProviderBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  PageContentProtoProviderBrowserTestMultiProcess() {
    feature_list_.InitAndEnableFeature(
        blink::features::kAIPageContentIncludePopupWindows);
  }
  ~PageContentProtoProviderBrowserTestMultiProcess() override = default;

  bool EnableProcessIsolation() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    PageContentProtoProviderBrowserTest::SetUpCommandLine(command_line);

    if (EnableProcessIsolation()) {
      content::IsolateAllSitesForTesting(command_line);
    } else {
      // TODO(khushalsagar): Enable tests which force a single renderer process
      // for all frames.
      // content::RenderProcessHost::SetMaxRendererProcessCount(1) is not
      // sufficient for that.
      GTEST_SKIP();
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       AIPageContentMultipleCrossSiteFrames) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_cross_site.html"), nullptr);

  for (size_t i = 0; i < 2; ++i) {
    auto* sub_frame = ChildFrameAt(web_contents()->GetPrimaryMainFrame(), i);
    ASSERT_TRUE(sub_frame);

    base::test::TestFuture<bool> future;
    sub_frame->GetRenderWidgetHost()->InsertVisualStateCallback(
        future.GetCallback());
    ASSERT_TRUE(future.Wait())
        << "Timeout waiting for subframe syncing with renderer";
  }

  LoadData(GetActionableAIPageContentOptions());

  const auto& root_node = ActionableContentRootNode();
  ASSERT_EQ(root_node.children_nodes().size(), 3);

  const auto& b_frame = root_node.children_nodes()[0];
  EXPECT_EQ(b_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& b_frame_data = b_frame.content_attributes().iframe_data();
  AssertValidOrigin(b_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(b_frame.content_attributes().is_ad_related());

  const auto& b_frame_root =
      ContentRootNodeForFrameActionableMode(b_frame.children_nodes()[0]);
  EXPECT_EQ(b_frame_root.children_nodes().size(), 1);
  AssertIsTextNode(b_frame_root.children_nodes()[0], "This page has no title.");
  const auto& b_geometry = b_frame.content_attributes().geometry();
  AssertRectsEqual(b_geometry.outer_bounding_box(),
                   b_geometry.visible_bounding_box());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& c_frame = root_node.children_nodes()[2];
  EXPECT_EQ(c_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& c_frame_data = c_frame.content_attributes().iframe_data();
  AssertValidOrigin(c_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(c_frame.content_attributes().is_ad_related());

  const auto& c_frame_root =
      ContentRootNodeForFrameActionableMode(c_frame.children_nodes()[0]);
  EXPECT_EQ(c_frame_root.children_nodes().size(), 1);
  AssertIsTextNode(c_frame_root.children_nodes()[0], "This page has no title.");
  const auto& c_geometry = c_frame.content_attributes().geometry();
  AssertRectsEqual(c_geometry.outer_bounding_box(),
                   c_geometry.visible_bounding_box());

  EXPECT_ALMOST_EQ(b_geometry.outer_bounding_box().width(),
                   c_geometry.outer_bounding_box().width());
  EXPECT_ALMOST_EQ(b_geometry.outer_bounding_box().height(),
                   c_geometry.outer_bounding_box().height());
  EXPECT_ALMOST_EQ(b_geometry.outer_bounding_box().y(),
                   c_geometry.outer_bounding_box().y());
  EXPECT_NE(b_geometry.outer_bounding_box().x(),
            c_geometry.outer_bounding_box().x());
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       AIPageContentMultipleMixedCrossSiteFrames) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_mixed_cross_site.html"),
           GetActionableAIPageContentOptions(/*include_same_site_only=*/true));

  const auto& root_node = ActionableContentRootNode();

  ASSERT_EQ(root_node.children_nodes().size(), 3);

  const auto& same_site_frame = root_node.children_nodes()[0];
  EXPECT_EQ(same_site_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& same_site_frame_data =
      same_site_frame.content_attributes().iframe_data();
  AssertValidOrigin(same_site_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(same_site_frame.content_attributes().is_ad_related());

  const auto& same_site_frame_root = ContentRootNodeForFrameActionableMode(
      same_site_frame.children_nodes()[0]);
  EXPECT_EQ(same_site_frame_root.children_nodes().size(), 1);
  AssertIsTextNode(same_site_frame_root.children_nodes()[0],
                   "This page has no title.");
  const auto& same_site_geometry =
      same_site_frame.content_attributes().geometry();
  AssertRectsEqual(same_site_geometry.outer_bounding_box(),
                   same_site_geometry.visible_bounding_box());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& cross_site_frame = root_node.children_nodes()[2];
  EXPECT_EQ(cross_site_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& cross_site_frame_data =
      cross_site_frame.content_attributes().iframe_data();

  // Ensure the frame data isn't populated and a redaction reason is included.
  EXPECT_FALSE(cross_site_frame.content_attributes().is_ad_related());
  EXPECT_FALSE(cross_site_frame_data.has_frame_data());
  EXPECT_TRUE(cross_site_frame_data.has_redacted_frame_metadata());
  EXPECT_EQ(cross_site_frame_data.redacted_frame_metadata().reason(),
            optimization_guide::proto::IframeData_RedactedFrameMetadata::
                REASON_CROSS_SITE);

  // The cross-site frame itself should have no children.
  EXPECT_EQ(cross_site_frame.children_nodes().size(), 0);

  const auto& cross_site_frame_geometry =
      cross_site_frame.content_attributes().geometry();
  AssertRectsEqual(cross_site_frame_geometry.outer_bounding_box(),
                   cross_site_frame_geometry.visible_bounding_box());

  EXPECT_ALMOST_EQ(same_site_geometry.outer_bounding_box().width(),
                   cross_site_frame_geometry.outer_bounding_box().width());
  EXPECT_ALMOST_EQ(same_site_geometry.outer_bounding_box().height(),
                   cross_site_frame_geometry.outer_bounding_box().height());
  EXPECT_ALMOST_EQ(same_site_geometry.outer_bounding_box().y(),
                   cross_site_frame_geometry.outer_bounding_box().y());
  EXPECT_NE(same_site_geometry.outer_bounding_box().x(),
            cross_site_frame_geometry.outer_bounding_box().x());
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       AIPageContentAdIframeExcluded) {
  LoadPage(https_server()->GetURL(
      "a.com",
      "/paragraph_iframe_partially_offscreen.html?domain=/cross-site/b.com/"));

  content::RenderFrameHost* child_rfh =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);

  // Mark the iframe as an ad frame from its own process.
  ASSERT_TRUE(
      content::ExecJs(child_rfh, "window.internals.setIsAdFrame(document);"));

  // Pre-check: Verify that without exclusion, the iframe content is included.
  LoadData(GetAIPageContentOptions());
  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1u);
  EXPECT_EQ(
      page_content().root_node().children_nodes()[0].children_nodes().size(),
      1u);

  auto options = GetAIPageContentOptions();
  options->non_salient_content_config =
      blink::mojom::NonSalientContentConfig::New();
  options->non_salient_content_config->exclude_ad_related = true;

  LoadData(std::move(options));

  // The iframe element itself is in the main frame, and it's not marked as
  // ad-related in the main frame's process. Thus it's included.
  // However, its content (the sub-document) is in its own process and is marked
  // as an ad frame. It should be skipped by AIPageContentAgent in that process.
  ASSERT_EQ(page_content().root_node().children_nodes().size(), 1u);
  // The iframe should have no children because its content was skipped.
  EXPECT_THAT(page_content().root_node().children_nodes()[0].children_nodes(),
              IsEmpty());
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       CrossOriginIframeRootGeometry) {
  LoadPage(https_server()->GetURL(
      "a.com", "/open_popup_iframe.html?domain=/cross-site/b.com/"));

  {
    auto* sub_frame = ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(sub_frame);

    base::test::TestFuture<bool> future;
    sub_frame->GetRenderWidgetHost()->InsertVisualStateCallback(
        future.GetCallback());
    ASSERT_TRUE(future.Wait())
        << "Timeout waiting for subframe syncing with renderer";
  }

  LoadData(GetActionableAIPageContentOptions());

  const auto& iframe_node = ActionableContentRootNode().children_nodes()[0];
  const auto& geometry =
      iframe_node.children_nodes()[0].content_attributes().geometry();
  AssertRectsEqual(geometry.visible_bounding_box(),
                   gfx::Rect(100, 100, 200, 300));
  AssertRectsEqual(geometry.outer_bounding_box(),
                   gfx::Rect(100, 100, 200, 300));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoProviderBrowserTestMultiProcess,
                         testing::Bool());

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentInnerWebContents) {
  LoadPage(https_server()->GetURL("a.com", "/iframe.html"), nullptr);

  content::WebContents::CreateParams inner_params(
      web_contents()->GetBrowserContext());
  std::unique_ptr<content::WebContents> inner_wc =
      content::WebContents::Create(inner_params);

  const GURL inner_url = https_server()->GetURL("b.com", "/simple.html");
  content::NavigationController::LoadURLParams load_params(inner_url);
  inner_wc->GetController().LoadURLWithParams(load_params);
  EXPECT_TRUE(content::WaitForLoadStop(inner_wc.get()));

  content::WebContents* inner_wc_ptr = inner_wc.get();

  content::RenderFrameHost* iframe_rfh =
      content::ChildFrameAt(web_contents(), 0);
  ASSERT_TRUE(iframe_rfh);

  base::test::TestFuture<content::RenderFrameHost*> future;
  iframe_rfh->PrepareForInnerWebContentsAttach(future.GetCallback());

  content::RenderFrameHost* frame_to_attach_to = future.Get();
  ASSERT_TRUE(frame_to_attach_to);

  web_contents()->AttachInnerWebContents(std::move(inner_wc),
                                         frame_to_attach_to,
                                         /*is_full_page=*/false);

  base::RunLoop run_loop2;
  GetAIPageContent(
      inner_wc_ptr, GetAIPageContentOptions(),
      base::BindOnce(&PageContentProtoProviderBrowserTest::SetPageContent,
                     base::Unretained(this), run_loop2.QuitClosure()));
  run_loop2.Run();

  EXPECT_TRUE(has_page_content());
  AssertHasText(page_content().root_node(), "Non empty simple page");
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       AIPageContentMetadata) {
  // TODO(crbug.com/403325367) When remote frames are supported, this same test
  // should also work with cross-site iframes ("/iframe_cross_site.html").
  LoadPage(https_server()->GetURL("a.com", "/iframe_same_site.html"), nullptr);

  auto options = blink::mojom::AIPageContentOptions::New();
  options->max_meta_elements = 32;
  LoadData(std::move(options));

  EXPECT_EQ(metadata().frame_metadata.size(), 3u);

  const auto& main_frame_metadata = metadata().frame_metadata[0];
  EXPECT_EQ(main_frame_metadata->url.GetHost(), "a.com");
  EXPECT_EQ(main_frame_metadata->meta_tags.size(), 1u);
  EXPECT_EQ(main_frame_metadata->meta_tags[0]->name, "author");
  EXPECT_EQ(main_frame_metadata->meta_tags[0]->content, "George");

  const auto& child_frame_metadata1 = metadata().frame_metadata[1];
  EXPECT_EQ(child_frame_metadata1->url.GetHost(), "a.com");
  EXPECT_EQ(child_frame_metadata1->meta_tags.size(), 1u);
  EXPECT_EQ(child_frame_metadata1->meta_tags[0]->name, "author");
  EXPECT_EQ(child_frame_metadata1->meta_tags[0]->content, "Gary");

  const auto& child_frame_metadata2 = metadata().frame_metadata[2];
  EXPECT_EQ(child_frame_metadata2->url.GetHost(), "a.com");
  EXPECT_EQ(child_frame_metadata2->meta_tags.size(), 1u);
  EXPECT_EQ(child_frame_metadata2->meta_tags[0]->name, "author");
  EXPECT_EQ(child_frame_metadata2->meta_tags[0]->content, "Gary");
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       AIPageContentFrameIdentifiersTheSame) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_same_site.html"), nullptr);

  LoadData();
  auto document_identifiers_1 = document_identifiers();
  LoadData();
  auto document_identifiers_2 = document_identifiers();
  EXPECT_EQ(3u, document_identifiers_1.size());
  EXPECT_EQ(3u, document_identifiers_2.size());
  for (const auto& [document_identifier_key, doc_ptr] :
       document_identifiers_1) {
    EXPECT_NE(document_identifiers_2.end(),
              document_identifiers_2.find(document_identifier_key));
    EXPECT_NE(nullptr, doc_ptr.AsRenderFrameHostIfValid());
    EXPECT_EQ(doc_ptr.AsRenderFrameHostIfValid(),
              document_identifiers_2[document_identifier_key]
                  .AsRenderFrameHostIfValid());
  }
}

int TreeDepth(const optimization_guide::proto::ContentNode& node) {
  int depth = 0;
  for (const auto& child : node.children_nodes()) {
    depth = std::max(depth, TreeDepth(child));
  }
  return depth + 1;
}

#if BUILDFLAG(IS_WIN)
#define MAYBE_DeepTree DISABLED_DeepTree
#else
#define MAYBE_DeepTree DeepTree
#endif
// TODO(crbug.com/425717554): This test is flaking on windows due to a renderer
// crash.
IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       MAYBE_DeepTree) {
  // Listen for ukm metrics.
  base::test::TestFuture<void> future;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ukm_recorder.SetOnAddEntryCallback(
      ukm::builders::OptimizationGuide_AIPageContentAgent::kEntryName,
      future.GetRepeatingCallback());

  LoadPage(https_server()->GetURL("/deep.html"));

  // deep.html has a tree depth of 202.  Expect mojo encoding to trim to less
  // than mojo's kMaxRecursionDepth of 200.
  EXPECT_LT(TreeDepth(page_content().root_node()), 200);

  // Ensure a ukm metric was recorded.
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::OptimizationGuide_AIPageContentAgent::kEntryName);
  EXPECT_EQ(1u, entries.size());
  auto* entry = entries[0].get();
  EXPECT_EQ(1, *ukm_recorder.GetEntryMetric(
                   entry, ukm::builders::OptimizationGuide_AIPageContentAgent::
                              kNodeDepthLimitExceededName));
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       DeepSparseTree) {
  // Listen for ukm metrics.
  base::test::TestFuture<void> future;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  ukm_recorder.SetOnAddEntryCallback(
      ukm::builders::OptimizationGuide_AIPageContentAgent::kEntryName,
      future.GetRepeatingCallback());

  LoadPage(https_server()->GetURL("/deep_sparse.html"));

  // deep_sparse.html has a dom tree depth of 202. Every other DIV is one that
  // will be skipped and not included in the mojo encoding.  If depth counting
  // is working properly, the limit should not be reached and the encoded depth
  // should be 103 (one for each unskipped div plus root and attributes).
  EXPECT_EQ(TreeDepth(page_content().root_node()), 103);

  // Ensure that no ukm metric was recorded.
  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::OptimizationGuide_AIPageContentAgent::kEntryName);
  EXPECT_EQ(0u, entries.size());
}

// Popups may be rendered as native OS-level widgets on Android and MacOS.
//
// TODO: b/450618828 - Enable on Fuchsia with proper geometry comparison.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_FUCHSIA)
IN_PROC_BROWSER_TEST_P(PageContentProtoProviderBrowserTestMultiProcess,
                       SelectInCrossOriginIframe) {
  LoadPage(https_server()->GetURL(
      "a.com", "/open_popup_iframe.html?domain=/cross-site/b.com/"));

  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);

  content::ShowPopupWidgetWaiter new_popup_waiter(web_contents(), iframe);

  // showPicker() is not allowed from cross-origin iframe for security reasons,
  // therefore simulating a user click.
  SimulateMouseClickAt(
      iframe->GetRenderWidgetHost(),
      GetCenterCoordinatesOfElementWithId(iframe, "select_input"));
  new_popup_waiter.Wait();

  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();

  const auto& iframe_node = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(popup_window.opener_document_id().serialized_token(),
            iframe_node.content_attributes()
                .iframe_data()
                .frame_data()
                .document_identifier()
                .serialized_token());

  EXPECT_EQ(iframe_node.children_nodes().size(), 1);
  const auto& iframe_node_root =
      ContentRootNodeForFrameActionableMode(iframe_node.children_nodes()[0]);
  const auto& select_node = iframe_node_root.children_nodes()[0];
  EXPECT_EQ(select_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(),
            select_node.content_attributes().common_ancestor_dom_node_id());

  const auto& popup_root = ContentRootNodeForFrameActionableMode(
      popup_window.root_node().children_nodes()[0]);
  const auto& select_node_in_popup = popup_root.children_nodes()[0];
  EXPECT_EQ(select_node_in_popup.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  const auto& select_node_geometry =
      select_node.content_attributes().geometry();
  const auto& select_node_in_popup_geometry =
      select_node_in_popup.content_attributes().geometry();
  // The y value is the bottom edge of the form element. The height of the form
  // element is 10px.
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10);

  EXPECT_EQ(popup_window.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(popup_window.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) &&
        // !BUILDFLAG(IS_FUCHSIA)

class ScaledPageContentProtoProviderBrowserTest
    : public PageContentProtoProviderBrowserTest {
 public:
  ScaledPageContentProtoProviderBrowserTest() {
    feature_list_.InitAndEnableFeature(
        blink::features::kAIPageContentIncludePopupWindows);
  }
  ~ScaledPageContentProtoProviderBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    content::ContentBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2.0");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ScaledPageContentProtoProviderBrowserTest, ScaleSizes) {
  // TODO(crbug.com/456812241): Re-enable this test on automotive once the test
  // is fixed.
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test is disabled on automotive due to flakiness.";
  }
#endif

  const gfx::Size window_bounds(web_contents()->GetSize());
  LoadPage(https_server()->GetURL("/simple.html"));

  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  AssertHasText(page_content().root_node(), "Non empty simple page");
  EXPECT_FALSE(
      page_content().root_node().content_attributes().has_interaction_info());

  // The viewport geometry should be scaled by the device scale factor.
  EXPECT_EQ(page_content().viewport_geometry().x(), 0);
  EXPECT_EQ(page_content().viewport_geometry().y(), 0);
  EXPECT_EQ(page_content().viewport_geometry().width(), window_bounds.width());
  EXPECT_EQ(page_content().viewport_geometry().height(),
            window_bounds.height());
}

// Popups may be rendered as native OS-level widgets on Android and Apple OSs.
//
// TODO: b/450618828 - Enable on Fuchsia with proper geometry comparison.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_FUCHSIA)
IN_PROC_BROWSER_TEST_F(ScaledPageContentProtoProviderBrowserTest,
                       SelectInMainFrame) {
  LoadPage(https_server()->GetURL("/open_popup.html"));

  content::ShowPopupWidgetWaiter new_popup_waiter(
      web_contents(), web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.getElementById('select_input').showPicker();"));
  new_popup_waiter.Wait();

  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& select_node = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(select_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  const auto& popup_root = ContentRootNodeForFrameActionableMode(
      page_content().popup_window().root_node().children_nodes()[0]);
  const auto& select_node_in_popup = popup_root.children_nodes()[0];
  EXPECT_EQ(select_node_in_popup.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  const auto& select_node_geometry =
      select_node.content_attributes().geometry();
  const auto& select_node_in_popup_geometry =
      select_node_in_popup.content_attributes().geometry();
  // The y value is the bottom edge of the form element. The height of the form
  // element is 10px.
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10 * 2);
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10 * 2);

  EXPECT_EQ(page_content().popup_window().visible_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(page_content().popup_window().visible_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10 * 2);
}
#endif  //  !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) &&
        //  !BUILDFLAG(IS_FUCHSIA)

bool ContainsRole(const optimization_guide::proto::ContentNode& node,
                  optimization_guide::proto::AnnotatedRole role) {
  for (const auto& r : node.content_attributes().annotated_roles()) {
    if (r == role) {
      return true;
    }
  }
  return false;
}

class PageContentProtoProviderBrowserTestPaidContentDisabled
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderBrowserTestPaidContentDisabled() {
    features_.InitAndDisableFeature(
        blink::features::kAIPageContentPaidContentAnnotation);
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, PaidContent) {
  LoadPage(https_server()->GetURL("/paid_content.html"));

  // The page contains paid content.
  EXPECT_TRUE(page_content()
                  .main_frame_data()
                  .paid_content_metadata()
                  .contains_paid_content());

  auto& nodes = page_content().root_node().children_nodes();
  EXPECT_EQ(nodes.size(), 2);
  EXPECT_FALSE(ContainsRole(
      nodes[0], optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT));
  EXPECT_TRUE(ContainsRole(
      nodes[1], optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestPaidContentDisabled,
                       PaidContentDisabled) {
  LoadPage(https_server()->GetURL("/paid_content.html"));

  // If the feature has been disabled, there should be no paid content metadata.
  EXPECT_FALSE(page_content().main_frame_data().has_paid_content_metadata());

  auto& nodes = page_content().root_node().children_nodes();
  EXPECT_EQ(nodes.size(), 2);
  EXPECT_FALSE(ContainsRole(
      nodes[0], optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT));
  EXPECT_FALSE(ContainsRole(
      nodes[1], optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT));
}

// Registers a tool named `name` in `rfh` with `window.toolManager`, and
// waits until the browser has registered it, which is when `registerTool()`'s
// promise resolves. The tool is annotated with `debugging: true` if `debugging`
// is true.
[[nodiscard]] bool RegisterScriptTool(content::RenderFrameHost* rfh,
                                      std::string_view name,
                                      bool debugging = false) {
  return content::ExecJs(rfh, content::JsReplace(R"(
    window.toolManager.registerTool({
      name: $1,
      execute: async () => 'ok',
      naturalLanguageProperties: {
        description: $1,
        inputSchema: {type: 'object'},
        outputSchema: {type: 'object'},
        annotations: {debugging: $2},
      },
    });
  )",
                                                 name, debugging));
}

class PageContentProtoProviderBrowserTestScriptTools
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderBrowserTestScriptTools() {
    features_.InitAndEnableFeature(blink::features::kWebMCP);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    PageContentProtoProviderBrowserTest::SetUpCommandLine(command_line);
    // For `window.toolManager`.
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures, "WebMCPv2");
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools, Basic) {
  LoadPage(https_server()->GetURL("/script_tool.html"));

  const auto& frame_data = page_content().main_frame_data();
  ASSERT_EQ(frame_data.script_tools().size(), 1u);

  const auto& tool = frame_data.script_tools().at(0);
  EXPECT_EQ(tool.name(), "echo");
  EXPECT_EQ(tool.description(), "echo input");
  EXPECT_EQ(tool.input_schema(),
            "{\"type\":\"object\",\"properties\":{\"text\":{\"description\":"
            "\"Value to echo\",\"type\":\"string\"}},\"required\":[\"text\"]}");
  EXPECT_FALSE(tool.has_output_schema());
  EXPECT_TRUE(tool.annotations().read_only());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools,
                       NoAnnotations) {
  LoadPage(https_server()->GetURL("/script_tool_no_annotation.html"));

  const auto& frame_data = page_content().main_frame_data();
  ASSERT_EQ(frame_data.script_tools().size(), 1u);

  const auto& tool = frame_data.script_tools().at(0);
  EXPECT_EQ(tool.name(), "echo");
  EXPECT_EQ(tool.description(), "echo input");
  EXPECT_EQ(tool.input_schema(),
            "{\"type\":\"object\",\"properties\":{\"text\":{\"description\":"
            "\"Value to echo\",\"type\":\"string\"}},\"required\":[\"text\"]}");
  EXPECT_FALSE(tool.annotations().read_only());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools,
                       NoInputSchema) {
  LoadPage(https_server()->GetURL("/script_tool_no_input_schema.html"));

  const auto& frame_data = page_content().main_frame_data();
  ASSERT_EQ(frame_data.script_tools().size(), 1u);

  const auto& tool = frame_data.script_tools().at(0);
  EXPECT_EQ(tool.name(), "echo");
  EXPECT_EQ(tool.description(), "echo input");
  EXPECT_FALSE(tool.has_input_schema());
  EXPECT_FALSE(tool.annotations().read_only());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools,
                       OutputSchema) {
  LoadPage(https_server()->GetURL("/script_tool_output_schema.html"));

  const auto& frame_data = page_content().main_frame_data();
  ASSERT_EQ(frame_data.script_tools().size(), 1u);

  const auto& tool = frame_data.script_tools().at(0);
  EXPECT_EQ(tool.name(), "echo");
  EXPECT_EQ(tool.description(), "echo input");
  EXPECT_EQ(tool.input_schema(),
            "{\"type\":\"object\",\"properties\":{\"text\":{\"description\":"
            "\"Value to echo\",\"type\":\"string\"}},\"required\":[\"text\"]}");
  EXPECT_EQ(tool.output_schema(),
            "{\"type\":\"object\",\"properties\":{\"text\":{\"description\":"
            "\"Echoed value\",\"type\":\"string\"}},\"required\":[\"text\"]}");
}

// A subframe's tools are only included if it has the `tool-composition`
// permissions policy, which is enabled for same-origin frames by default and
// can be delegated to cross-origin frames with the `allow` attribute.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools,
                       SubframeToolCompositionPolicy) {
  LoadPage(https_server()->GetURL("a.com", "/iframe_cross_site.html"), nullptr);

  // Both cross-origin frames get the `tools` policy, so they can register
  // tools, but only `frame2` gets `tool-composition`.
  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(content::ExecJs(main_rfh, R"(
    document.getElementById('frame1').setAttribute('allow', 'tools');
    document.getElementById('frame2').setAttribute(
        'allow', 'tools; tool-composition');
  )"));
  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), "frame1",
      https_server()->GetURL("b.com", "/title1.html")));
  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), "frame2",
      https_server()->GetURL("c.com", "/title1.html")));

  content::RenderFrameHost* disallowed_subframe =
      content::ChildFrameAt(main_rfh, 0);
  content::RenderFrameHost* allowed_subframe =
      content::ChildFrameAt(main_rfh, 1);
  ASSERT_TRUE(disallowed_subframe);
  ASSERT_TRUE(allowed_subframe);

  ASSERT_TRUE(RegisterScriptTool(disallowed_subframe, "subframe_tool"));
  ASSERT_TRUE(RegisterScriptTool(allowed_subframe, "subframe_tool"));

  LoadData();

  std::vector<const proto::ContentNode*> iframe_nodes;
  for (const auto& node : page_content().root_node().children_nodes()) {
    if (node.content_attributes().has_iframe_data()) {
      iframe_nodes.push_back(&node);
    }
  }
  ASSERT_EQ(iframe_nodes.size(), 2u);

  EXPECT_THAT(iframe_nodes[0]
                  ->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .script_tools(),
              IsEmpty());

  const auto& allowed_tools = iframe_nodes[1]
                                  ->content_attributes()
                                  .iframe_data()
                                  .frame_data()
                                  .script_tools();
  ASSERT_EQ(allowed_tools.size(), 1);
  EXPECT_EQ(allowed_tools[0].name(), "subframe_tool");
}

// Tools annotated with `debugging: true` are not included.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestScriptTools,
                       DebuggingToolsExcluded) {
  LoadPage(https_server()->GetURL("/title1.html"), nullptr);

  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(RegisterScriptTool(main_rfh, "regular_tool"));
  ASSERT_TRUE(
      RegisterScriptTool(main_rfh, "debugging_tool", /*debugging=*/true));

  LoadData();

  const auto& tools = page_content().main_frame_data().script_tools();
  ASSERT_EQ(tools.size(), 1);
  EXPECT_EQ(tools[0].name(), "regular_tool");

  const std::string& document_id =
      page_content().main_frame_data().document_identifier().serialized_token();
  ASSERT_TRUE(script_tool_ids().contains(document_id));
  EXPECT_THAT(script_tool_ids().at(document_id),
              testing::ElementsAre(testing::Key("regular_tool")));
}

class PageContentProtoProviderBrowserTestMediaData
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderBrowserTestMediaData()
      : features_(features::kAnnotatedPageContentWithMediaData) {}

  void WaitForMediaPlaybackStart(content::WebContents* web_contents) {
    content::MediaStartStopObserver observer(
        web_contents, content::MediaStartStopObserver::Type::kStart);
    ASSERT_EQ(base::Value(), content::EvalJs(web_contents, "play()"));
    observer.Wait();
  }

  void WaitForMediaPlaybackStop(content::WebContents* web_contents) {
    content::MediaStartStopObserver observer(
        web_contents, content::MediaStartStopObserver::Type::kStop);
    ASSERT_EQ(base::Value(), content::EvalJs(web_contents, "pause()"));
    observer.Wait();
  }

  media_session::MediaMetadata GetExpectedMetadata() {
    media_session::MediaMetadata metadata;
    metadata.title = u"test title";
    metadata.artist = u"test artist";
    metadata.album = u"test album";
    metadata.source_title = base::ASCIIToUTF16(base::StringPrintf(
        "%s:%u", https_server()->GetIPLiteralString(), https_server()->port()));
    return metadata;
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestMediaData,
                       NoMediaData) {
  LoadPage(https_server()->GetURL("/media_data/video.html"));
  EXPECT_FALSE(page_content().main_frame_data().has_media_data());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestMediaData,
                       VideoInMainFrame) {
  media_session::test::MockMediaSessionMojoObserver observer(
      *content::MediaSession::Get(web_contents()));
  LoadPage(https_server()->GetURL("/media_data/video.html"), nullptr);

  auto mock_provider = std::make_unique<MockMediaTranscriptProvider>();
  proto::MediaTranscript transcript;
  transcript.set_text("foo");
  transcript.set_start_timestamp_milliseconds(1000);
  EXPECT_CALL(*mock_provider, GetTranscriptsForFrame)
      .WillOnce(
          testing::Return(std::vector<proto::MediaTranscript>{transcript}));
  MediaTranscriptProvider::SetFor(web_contents(), std::move(mock_provider));

  WaitForMediaPlaybackStart(web_contents());
  ASSERT_EQ(base::Value(), content::EvalJs(web_contents(), "setupPosition()"));
  media_session::MediaPosition position(
      /*playback_rate=*/1.0, /*duration=*/base::Seconds(10),
      /*position=*/base::Seconds(5), /*end_of_media=*/false);
  observer.WaitForExpectedPosition(position);
  LoadData();

  // Check that the main frame has media data.
  EXPECT_TRUE(page_content().main_frame_data().has_media_data());
  const auto& media_data = page_content().main_frame_data().media_data();
  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MediaDataType::MEDIA_DATA_TYPE_VIDEO);
  EXPECT_EQ(media_data.duration_milliseconds(), 10000);
  EXPECT_TRUE(media_data.is_playing());
  EXPECT_EQ(media_data.transcripts().size(), 1);
  EXPECT_EQ(media_data.transcripts(0).text(), "foo");
  EXPECT_EQ(media_data.transcripts(0).start_timestamp_milliseconds(), 1000);

  // The metadata title is default to the page title if not set.
  EXPECT_EQ(media_data.title(), "Test page showing a video");
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestMediaData,
                       UpdateVideoInMainFrame) {
  media_session::test::MockMediaSessionMojoObserver observer(
      *content::MediaSession::Get(web_contents()));
  LoadPage(https_server()->GetURL("/media_data/video.html"));

  // Start the media playback to ensure the media player is added to the media
  // session and then stop playing.
  WaitForMediaPlaybackStart(web_contents());
  WaitForMediaPlaybackStop(web_contents());

  // Update the video with media session API calls.
  ASSERT_EQ(base::Value(), content::EvalJs(web_contents(), "setupMetadata()"));
  observer.WaitForExpectedMetadata(GetExpectedMetadata());
  ASSERT_EQ(base::Value(), content::EvalJs(web_contents(), "setupPosition()"));
  media_session::MediaPosition position(
      /*playback_rate=*/1.0, /*duration=*/base::Seconds(10),
      /*position=*/base::Seconds(5), /*end_of_media=*/false);
  observer.WaitForExpectedPosition(position);
  LoadData();

  // Check that the main frame has media data with updated fields.
  EXPECT_TRUE(page_content().main_frame_data().has_media_data());
  const auto& media_data = page_content().main_frame_data().media_data();
  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MediaDataType::MEDIA_DATA_TYPE_VIDEO);
  EXPECT_EQ(media_data.duration_milliseconds(), 10000);
  EXPECT_FALSE(media_data.is_playing());
  EXPECT_EQ(media_data.title(), "test title");
  EXPECT_EQ(media_data.artist(), "test artist");
  EXPECT_EQ(media_data.album(), "test album");
  EXPECT_EQ(media_data.transcripts().size(), 0);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestMediaData,
                       VideoInIframe) {
  media_session::test::MockMediaSessionMojoObserver observer(
      *content::MediaSession::Get(web_contents()));
  LoadPage(https_server()->GetURL("/media_data/video_in_iframe.html"), nullptr);
  WaitForMediaPlaybackStart(web_contents());
  ASSERT_EQ(base::Value(), content::EvalJs(web_contents(), "setupPosition()"));
  media_session::MediaPosition position(
      /*playback_rate=*/1.0, /*duration=*/base::Seconds(10),
      /*position=*/base::Seconds(5), /*end_of_media=*/false);
  observer.WaitForExpectedPosition(position);
  LoadData();

  EXPECT_FALSE(page_content().main_frame_data().has_media_data());

  // Check that the iframe has media data.
  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& iframe = page_content().root_node().children_nodes()[0];
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_data = iframe.content_attributes().iframe_data();
  EXPECT_TRUE(iframe_data.frame_data().has_media_data());
  const auto& media_data = iframe_data.frame_data().media_data();

  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MediaDataType::MEDIA_DATA_TYPE_VIDEO);
  EXPECT_EQ(media_data.duration_milliseconds(), 10000);
  EXPECT_TRUE(media_data.is_playing());
  EXPECT_EQ(media_data.transcripts().size(), 0);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestMediaData,
                       VideoHasOnlyTranscripts) {
  LoadPage(https_server()->GetURL("/media_data/video.html"), nullptr);

  auto mock_provider = std::make_unique<MockMediaTranscriptProvider>();
  proto::MediaTranscript transcript;
  transcript.set_text("foo");
  transcript.set_start_timestamp_milliseconds(1000);
  EXPECT_CALL(*mock_provider, GetTranscriptsForFrame)
      .WillOnce(
          testing::Return(std::vector<proto::MediaTranscript>{transcript}));
  MediaTranscriptProvider::SetFor(web_contents(), std::move(mock_provider));

  LoadData();

  // Check that the main frame has media data with transcripts.
  EXPECT_TRUE(page_content().main_frame_data().has_media_data());
  const auto& media_data = page_content().main_frame_data().media_data();
  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MediaDataType::MEDIA_DATA_TYPE_UNKNOWN);
  EXPECT_EQ(media_data.transcripts().size(), 1);
  EXPECT_EQ(media_data.transcripts(0).text(), "foo");
  EXPECT_EQ(media_data.transcripts(0).start_timestamp_milliseconds(), 1000);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       FormRedactionDecisions) {
  LoadPage(https_server()->GetURL("/redaction.html"));

  EXPECT_EQ(page_content().root_node().children_nodes().size(), 1);
  const auto& form_node = page_content().root_node().children_nodes()[0];
  EXPECT_EQ(form_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM);

  ASSERT_TRUE(form_node.content_attributes().has_form_data());
  const auto& form_data = form_node.content_attributes().form_data();
  // The fixture sets the form action to an absolute-path relative URL, which
  // should resolve against the document URL.
  EXPECT_EQ(form_data.action_url(), https_server()->GetURL("/initial").spec());

  ASSERT_EQ(form_node.children_nodes().size(), 5);

  // Text input should have no redaction necessary
  const auto& text_input = form_node.children_nodes()[0];
  EXPECT_EQ(text_input.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  ASSERT_TRUE(text_input.content_attributes().has_form_control_data());
  EXPECT_EQ(
      text_input.content_attributes().form_control_data().redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);

  AssertIsTextNode(form_node.children_nodes()[1], " ");

  // Empty password should be unredacted
  const auto& empty_password = form_node.children_nodes()[2];
  EXPECT_EQ(empty_password.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  ASSERT_TRUE(empty_password.content_attributes().has_form_control_data());
  EXPECT_EQ(
      empty_password.content_attributes()
          .form_control_data()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);

  AssertIsTextNode(form_node.children_nodes()[3], " ");

  // Filled password should be redacted
  const auto& filled_password = form_node.children_nodes()[4];
  EXPECT_EQ(filled_password.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  ASSERT_TRUE(filled_password.content_attributes().has_form_control_data());
  EXPECT_EQ(
      filled_password.content_attributes()
          .form_control_data()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  // Change the filled password field to text type and verify it's still
  // redacted
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "const form = document.querySelector('form');"
      "form.action = 'https://example.com/submit';"
      "document.getElementById('filled-password').type = 'text';"));
  LoadData();

  // Re-examine the form after updating both the action and field type.
  const auto& form_node_after = page_content().root_node().children_nodes()[0];
  ASSERT_EQ(form_node_after.children_nodes().size(), 5);
  ASSERT_TRUE(form_node_after.content_attributes().has_form_data());
  EXPECT_EQ(form_node_after.content_attributes().form_data().action_url(),
            "https://example.com/submit");
  const auto& changed_field = form_node_after.children_nodes()[4];
  EXPECT_EQ(changed_field.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  ASSERT_TRUE(changed_field.content_attributes().has_form_control_data());
  // Should still be redacted even though type changed to text
  EXPECT_EQ(
      changed_field.content_attributes()
          .form_control_data()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  // Finally, swap to a relative action path to confirm it resolves against the
  // document URL rather than remaining relative.
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.querySelector('form').action = 'relative/next';"));
  LoadData();

  const auto& form_node_relative =
      page_content().root_node().children_nodes()[0];
  ASSERT_TRUE(form_node_relative.content_attributes().has_form_data());
  EXPECT_EQ(form_node_relative.content_attributes().form_data().action_url(),
            https_server()->GetURL("/relative/next").spec());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       FragmentVisibleBoundingBoxes) {
  LoadPage(https_server()->GetURL("/fragment_boxes.html"),
           GetActionableAIPageContentOptions());

  // Contents of fragment_boxes.html:
  // <!DOCTYPE html>
  // <body style = "font: 10px/10px monospace">
  //   <!--
  //   The really super [quick
  //   brown fox] jumps over the
  //   lazy dog.
  //   -->
  //.  <section style = "width: 25ch;">
  //     The really super <a href = "#">quick brown fox</a>
  //     jumps over the lazy dog.
  //   </section>
  // <body>

  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 1);
  const auto& section = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(section.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(section.children_nodes().size(), 3);

  const auto& before_text = section.children_nodes()[0];
  const auto& link = section.children_nodes()[1];
  EXPECT_EQ(link.children_nodes().size(), 1);
  const auto& link_text = link.children_nodes()[0];
  const auto& after_text = section.children_nodes()[2];

  EXPECT_EQ(before_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(link.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  EXPECT_EQ(after_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);

  // Nodes with 0 fragment_visible_bounding_boxes: before_text.
  // Nodes with 2 fragment_visible_bounding_boxes: link, link_text and
  // after_text.
  // For the nodes that have them, the following is true:
  // 1. The fragment boxes fit inside the visible_bounding_box
  // 2. The second fragment box is below the first box.

  ASSERT_EQ(before_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes()
                .size(),
            0);

  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes()
                .size(),
            2);
  // The top of the link's first fragment == top of its visible box.
  ASSERT_EQ(link.content_attributes().geometry().visible_bounding_box().y(),
            link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .y());
  // The left of the link's first fragment > left of its visible box.
  ASSERT_LT(link.content_attributes().geometry().visible_bounding_box().x(),
            link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .x());
  // The left of the second fragment == the the left of its visible box.
  ASSERT_EQ(link.content_attributes().geometry().visible_bounding_box().x(),
            link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .x());
  // The second fragment box starts below the first.
  ASSERT_LT(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .y(),
            link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .y());

  ASSERT_EQ(link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes()
                .size(),
            2);

  // The link and link text have the same fragment bounding boxes.
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .x(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .x());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .y(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .y());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .width(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .width());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .height(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .height());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .x(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .x());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .y(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .y());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .width(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .width());
  ASSERT_EQ(link.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .height(),
            link_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .height());

  ASSERT_EQ(after_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes()
                .size(),
            2);

  // The second fragment bounding box starts below the first.
  ASSERT_LT(after_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(0)
                .y(),
            after_text.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes(1)
                .y());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, DisabledButton) {
  LoadPage(https_server()->GetURL("/disabled_button.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 1);
  const auto& button = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(button.content_attributes().has_interaction_info());
  const auto& interaction_info = button.content_attributes().interaction_info();
  EXPECT_TRUE(interaction_info.clickability_reasons().empty());
  EXPECT_TRUE(interaction_info.is_disabled());
  EXPECT_THAT(
      interaction_info.interaction_disabled_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_DISABLED));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AriaDisabledButton) {
  LoadPage(https_server()->GetURL("/aria_disabled_button.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 1);
  const auto& button = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(button.content_attributes().has_interaction_info());
  const auto& interaction_info = button.content_attributes().interaction_info();
  EXPECT_THAT(
      interaction_info.clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));
  EXPECT_FALSE(interaction_info.is_disabled());
  EXPECT_THAT(interaction_info.interaction_disabled_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::
                      INTERACTION_DISABLED_REASON_ARIA_DISABLED));
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       CursorNotAllowedButton) {
  LoadPage(https_server()->GetURL("/cursor_not_allowed_button.html"),
           GetActionableAIPageContentOptions());
  EXPECT_EQ(page_content().version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(ActionableContentRootNode().children_nodes().size(), 1);
  const auto& button = ActionableContentRootNode().children_nodes()[0];
  ASSERT_TRUE(button.content_attributes().has_interaction_info());
  const auto& interaction_info = button.content_attributes().interaction_info();
  EXPECT_THAT(
      interaction_info.clickability_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));
  EXPECT_FALSE(interaction_info.is_disabled());
  EXPECT_THAT(interaction_info.interaction_disabled_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::
                      INTERACTION_DISABLED_REASON_CURSOR_NOT_ALLOWED));
}

// Popups may be rendered as native OS-level widgets on Android, MacOS, and iOS.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_IOS)
class PageContentProtoProviderPopupBrowserTest
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderPopupBrowserTest() {
    feature_list_.InitAndEnableFeature(
        blink::features::kAIPageContentIncludePopupWindows);
  }
  ~PageContentProtoProviderPopupBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO: b/450618828 - Enable on Fuchsia with proper geometry comparison.
#if !BUILDFLAG(IS_FUCHSIA)
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderPopupBrowserTest,
                       SelectInMainFrame) {
  LoadPage(https_server()->GetURL("/open_popup.html"));

  content::ShowPopupWidgetWaiter new_popup_waiter(
      web_contents(), web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.getElementById('select_input').showPicker();"));
  new_popup_waiter.Wait();

  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();
  EXPECT_EQ(popup_window.opener_document_id().serialized_token(),
            page_content()
                .main_frame_data()
                .document_identifier()
                .serialized_token());

  const auto& select_node = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(select_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(),
            select_node.content_attributes().common_ancestor_dom_node_id());

  const auto& popup_root = ContentRootNodeForFrameActionableMode(
      popup_window.root_node().children_nodes()[0]);

  const auto& select_node_in_popup = popup_root.children_nodes()[0];
  EXPECT_EQ(select_node_in_popup.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  const auto& select_options_in_popup =
      select_node_in_popup.content_attributes()
          .form_control_data()
          .select_options();
  ASSERT_EQ(select_options_in_popup.size(), 2);
  EXPECT_EQ(select_options_in_popup[0].text(), "Option 1");
  EXPECT_EQ(select_options_in_popup[1].text(), "Option 2");
  EXPECT_GT(select_node_in_popup.content_attributes()
                .interaction_info()
                .document_scoped_z_order(),
            0);

  const auto& select_node_geometry =
      select_node.content_attributes().geometry();
  const auto& select_node_in_popup_geometry =
      select_node_in_popup.content_attributes().geometry();
  // The y value is the bottom edge of the form element. The height of the form
  // element is 10px.
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10);

  EXPECT_EQ(popup_window.visible_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(popup_window.visible_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderPopupBrowserTest,
                       SelectInSameOriginIframe) {
  LoadPage(https_server()->GetURL("a.com", "/open_popup_iframe.html"));

  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);

  content::ShowPopupWidgetWaiter new_popup_waiter(web_contents(), iframe);
  // Focus the <select> first, since the browser only shows popups created by
  // the focused frame.
  ASSERT_TRUE(content::ExecJs(iframe, R"(
      const select = document.getElementById('select_input');
      select.focus();
      select.showPicker();
  )"));
  new_popup_waiter.Wait();

  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();

  const auto& iframe_node = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(popup_window.opener_document_id().serialized_token(),
            iframe_node.content_attributes()
                .iframe_data()
                .frame_data()
                .document_identifier()
                .serialized_token());

  EXPECT_EQ(iframe_node.children_nodes().size(), 1);
  const auto& iframe_node_root =
      ContentRootNodeForFrameActionableMode(iframe_node.children_nodes()[0]);
  const auto& select_node = iframe_node_root.children_nodes()[0];
  EXPECT_EQ(select_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(),
            select_node.content_attributes().common_ancestor_dom_node_id());

  const auto& popup_root = ContentRootNodeForFrameActionableMode(
      popup_window.root_node().children_nodes()[0]);
  const auto& select_node_in_popup = popup_root.children_nodes()[0];
  EXPECT_EQ(select_node_in_popup.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  const auto& select_options_in_popup =
      select_node_in_popup.content_attributes()
          .form_control_data()
          .select_options();
  ASSERT_EQ(select_options_in_popup.size(), 2);
  EXPECT_EQ(select_options_in_popup[0].text(), "Option 1");
  EXPECT_EQ(select_options_in_popup[1].text(), "Option 2");
  EXPECT_GT(select_node_in_popup.content_attributes()
                .interaction_info()
                .document_scoped_z_order(),
            0);

  const auto& select_node_geometry =
      select_node.content_attributes().geometry();
  const auto& select_node_in_popup_geometry =
      select_node_in_popup.content_attributes().geometry();
  // The y value is the bottom edge of the form element. The height of the form
  // element is 10px.
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10);

  EXPECT_EQ(popup_window.visible_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(popup_window.visible_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderPopupBrowserTest,
                       SelectInCrossOriginIframe) {
  LoadPage(https_server()->GetURL(
      "a.com", "/open_popup_iframe.html?domain=/cross-site/b.com/"));

  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);

  content::ShowPopupWidgetWaiter new_popup_waiter(web_contents(), iframe);

  // showPicker() is not allowed from cross-origin iframe for security reasons,
  // therefore simulating a user click.
  SimulateMouseClickAt(
      iframe->GetRenderWidgetHost(),
      GetCenterCoordinatesOfElementWithId(iframe, "select_input"));
  new_popup_waiter.Wait();

  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();

  const auto& iframe_node = ActionableContentRootNode().children_nodes()[0];
  EXPECT_EQ(popup_window.opener_document_id().serialized_token(),
            iframe_node.content_attributes()
                .iframe_data()
                .frame_data()
                .document_identifier()
                .serialized_token());

  EXPECT_EQ(iframe_node.children_nodes().size(), 1);
  const auto& iframe_node_root =
      ContentRootNodeForFrameActionableMode(iframe_node.children_nodes()[0]);
  const auto& select_node = iframe_node_root.children_nodes()[0];
  EXPECT_EQ(select_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(),
            select_node.content_attributes().common_ancestor_dom_node_id());

  const auto& popup_root = ContentRootNodeForFrameActionableMode(
      popup_window.root_node().children_nodes()[0]);
  const auto& select_node_in_popup = popup_root.children_nodes()[0];
  EXPECT_EQ(select_node_in_popup.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  const auto& select_node_geometry =
      select_node.content_attributes().geometry();
  const auto& select_node_in_popup_geometry =
      select_node_in_popup.content_attributes().geometry();
  // The y value is the bottom edge of the form element. The height of the form
  // element is 10px.
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.outer_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().x(),
            select_node_geometry.visible_bounding_box().x());
  EXPECT_EQ(select_node_in_popup_geometry.visible_bounding_box().y(),
            select_node_geometry.visible_bounding_box().y() + 10);

  EXPECT_EQ(popup_window.visible_bounding_box().x(),
            select_node_geometry.outer_bounding_box().x());
  EXPECT_EQ(popup_window.visible_bounding_box().y(),
            select_node_geometry.outer_bounding_box().y() + 10);
}
#endif  // !BUILDFLAG(IS_FUCHSIA)

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderPopupBrowserTest, ColorPicker) {
  LoadPage(https_server()->GetURL("/open_popup.html"), nullptr);

  content::ShowPopupWidgetWaiter new_popup_waiter(
      web_contents(), web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.getElementById('color_input').click();"));
  new_popup_waiter.Wait();

  LoadData();
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();
  EXPECT_EQ(popup_window.opener_document_id().serialized_token(),
            page_content()
                .main_frame_data()
                .document_identifier()
                .serialized_token());

  const auto& color_node = page_content().root_node().children_nodes()[1];
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(),
            color_node.content_attributes().common_ancestor_dom_node_id());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderPopupBrowserTest,
                       NodeIdAllowlist_DefaultModePopupOpenerRemainsIdBacked) {
  LoadPage(https_server()->GetURL("a.com", "/open_popup_iframe.html"), nullptr);

  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);

  content::ShowPopupWidgetWaiter new_popup_waiter(web_contents(), iframe);
  // Focus the <select> first, since the browser only shows popups created by
  // the focused frame.
  ASSERT_TRUE(content::ExecJs(iframe, R"(
      const select = document.getElementById('select_input');
      select.focus();
      select.showPicker();
  )"));
  new_popup_waiter.Wait();

  auto request = CreateDefaultNodeIdAllowlistPolicyOptionsForTest();
  LoadData(std::move(request));
  ASSERT_TRUE(page_content().has_popup_window());

  const auto& popup_window = page_content().popup_window();
  ASSERT_GT(popup_window.opener_common_ancestor_dom_node_id(), 0);

  const auto* opener_node = FindFirstNodeWithDomNodeId(
      page_content().root_node(),
      popup_window.opener_common_ancestor_dom_node_id());
  ASSERT_TRUE(opener_node);
  EXPECT_EQ(opener_node->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
}
#endif

class PageContentProtoProviderSubframeTimeoutBrowserTest
    : public PageContentProtoProviderBrowserTestMultiProcess {
 public:
  PageContentProtoProviderSubframeTimeoutBrowserTest() {
    // Shorter timeout for quicker tests
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGetAIPageContentSubframeTimeoutEnabled,
          {{"timeout", "100ms"}}}},
        /*disabled_features=*/
        {{features::kGetAIPageContentMainFrameTimeoutEnabled}});
  }

  base::TimeDelta GetTimeout() { return base::Milliseconds(100); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoProviderSubframeTimeoutBrowserTest,
                         testing::Bool());

class PageContentProtoProviderMainFrameTimeoutBrowserTest
    : public PageContentProtoProviderBrowserTestMultiProcess {
 public:
  PageContentProtoProviderMainFrameTimeoutBrowserTest() {
    // Shorter timeout for quicker tests
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kGetAIPageContentMainFrameTimeoutEnabled,
        {{"timeout", "100ms"}});
  }

  base::TimeDelta GetTimeout() { return base::Milliseconds(100); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoProviderMainFrameTimeoutBrowserTest,
                         testing::Bool());

class PageContentProtoProviderSubframeTimeoutDisabledBrowserTest
    : public PageContentProtoProviderBrowserTestMultiProcess {
 public:
  PageContentProtoProviderSubframeTimeoutDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kGetAIPageContentSubframeTimeoutEnabled);
  }

  base::TimeDelta GetTimeout() { return base::Milliseconds(100); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    PageContentProtoProviderSubframeTimeoutDisabledBrowserTest,
    testing::Bool());

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderSubframeTimeoutBrowserTest,
                       IFrameAIPageContentAgentRespondsSlowly) {
  // Load the page, but don't load the APC yet.
  LoadPage(https_server()->GetURL("a.com", "/iframe_cross_site.html"),
           /*options=*/nullptr);

  // Make the second child frame non-responsive.
  content::RenderFrameHost* child_frame_2 =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(child_frame_2);
  NoResponseAIPageContentAgent no_response_agent(child_frame_2);

  base::TimeTicks start = base::TimeTicks::Now();

  // Request the APC for the main frame.
  LoadData(GetActionableAIPageContentOptions());

  base::TimeDelta elapsed_time = base::TimeTicks::Now() - start;

  // The APC should have waited for the subframe to timeout.
  EXPECT_GE(elapsed_time, GetTimeout());

  const auto& root_node = ActionableContentRootNode();
  EXPECT_EQ(root_node.children_nodes().size(), 3);

  const auto& b_frame = root_node.children_nodes()[0];
  EXPECT_EQ(b_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& b_frame_data = b_frame.content_attributes().iframe_data();
  AssertValidOrigin(b_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(b_frame.content_attributes().is_ad_related());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& c_frame = root_node.children_nodes()[2];
  EXPECT_EQ(c_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  // We didn't wait for the frame to respond, so the iframe data is defaulted.
  const auto& c_frame_data = c_frame.content_attributes().iframe_data();
  EXPECT_FALSE(c_frame_data.frame_data().has_security_origin());
  EXPECT_EQ(c_frame.children_nodes_size(), 0);
  EXPECT_FALSE(c_frame.content_attributes().is_ad_related());
}

IN_PROC_BROWSER_TEST_P(
    PageContentProtoProviderSubframeTimeoutDisabledBrowserTest,
    InFrameAIPageContentAgentRespondsSlowly) {
  // Load the page, but don't load the APC yet.
  LoadPage(https_server()->GetURL("a.com", "/iframe_cross_site.html"),
           /*options=*/nullptr);

  // Make the second child frame non-responsive.
  content::RenderFrameHost* child_frame_2 =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(child_frame_2);
  NoResponseAIPageContentAgent no_response_agent(child_frame_2);

  // Request the APC for the main frame, but don't wait for a response.
  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // Wait for the default timeout to pass.
  base::RunLoop timer_run_loop;
  base::OneShotTimer timer;
  base::TimeDelta default_timeout =
      features::kGetAIPageContentSubframeTimeoutParam.default_value;
  timer.Start(FROM_HERE, default_timeout, timer_run_loop.QuitClosure());
  timer_run_loop.Run();

  // The APC should still be pending as the timeout was disabled.
  EXPECT_FALSE(loading_run_loop.AnyQuitCalled());

  // Now, let the subframe respond.
  no_response_agent.Respond();
  loading_run_loop.Run();

  const auto& root_node = ActionableContentRootNode();
  EXPECT_EQ(root_node.children_nodes().size(), 3);

  const auto& b_frame = root_node.children_nodes()[0];
  EXPECT_EQ(b_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& b_frame_data = b_frame.content_attributes().iframe_data();
  AssertValidOrigin(b_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(b_frame.content_attributes().is_ad_related());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& c_frame = root_node.children_nodes()[2];
  EXPECT_EQ(c_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& c_frame_data = c_frame.content_attributes().iframe_data();
  AssertValidOrigin(c_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(c_frame.content_attributes().is_ad_related());
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderSubframeTimeoutBrowserTest,
                       MainFrameAIPageContentAgentRespondsSlowly) {
  // Load the page, but don't load the APC yet.
  LoadPage(https_server()->GetURL("a.com", "/iframe_cross_site.html"),
           /*options=*/nullptr);

  // Make the main frame non-responsive.
  NoResponseAIPageContentAgent no_response_agent(
      web_contents()->GetPrimaryMainFrame());

  // Request the APC for the main frame, but don't wait for a response.
  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // Wait for the timeout time to pass.
  base::RunLoop timer_run_loop;
  base::OneShotTimer timer;
  timer.Start(FROM_HERE, GetTimeout(), timer_run_loop.QuitClosure());
  timer_run_loop.Run();

  // The APC should still be pending as the timeout only applies to subframes.
  EXPECT_FALSE(loading_run_loop.AnyQuitCalled());

  // Now, let the main frame respond.
  no_response_agent.Respond();
  loading_run_loop.Run();

  const auto& root_node = ActionableContentRootNode();
  EXPECT_EQ(root_node.children_nodes().size(), 3);

  const auto& b_frame = root_node.children_nodes()[0];
  EXPECT_EQ(b_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& b_frame_data = b_frame.content_attributes().iframe_data();
  AssertValidOrigin(b_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(b_frame.content_attributes().is_ad_related());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& c_frame = root_node.children_nodes()[2];
  EXPECT_EQ(c_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& c_frame_data = c_frame.content_attributes().iframe_data();
  AssertValidOrigin(c_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(c_frame.content_attributes().is_ad_related());
}

IN_PROC_BROWSER_TEST_P(PageContentProtoProviderMainFrameTimeoutBrowserTest,
                       MainFrameAIPageContentAgentRespondsSlowly) {
  // Load the page, but don't load the APC yet.
  LoadPage(https_server()->GetURL("a.com", "/simple.html"),
           /*options=*/nullptr);

  base::HistogramTester histogram_tester;

  // Make the main frame non-responsive.
  NoResponseAIPageContentAgent no_response_agent(
      web_contents()->GetPrimaryMainFrame());

  // Request the APC for the main frame, but don't wait for a response.
  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // Wait for the timeout time to pass.
  base::RunLoop timer_run_loop;
  base::OneShotTimer timer;
  timer.Start(FROM_HERE, GetTimeout(), timer_run_loop.QuitClosure());
  timer_run_loop.Run();

  // The APC should have timed out.
  EXPECT_TRUE(loading_run_loop.AnyQuitCalled());
  histogram_tester.ExpectUniqueSample(
      kAIPageContentExtractionStatusHistogram,
      AIPageContentExtractionStatus::kMainFrameTimeout, 1);
}

// Regression test for crbug.com/497815610.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentDisplayLockedIframe) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = '<iframe style=\"content-visibility: hidden\" "
      "srcdoc=\"<div>hidden iframe text</div>\"></iframe>';"));

  // Ensure visuals are updated.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  LoadData(GetActionableAIPageContentOptions());

  const auto& root_node = ActionableContentRootNode();
  ASSERT_EQ(root_node.children_nodes().size(), 1u);

  const auto& iframe = root_node.children_nodes()[0];
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  const auto& iframe_data = iframe.content_attributes().iframe_data();
  EXPECT_TRUE(iframe_data.has_frame_data());
  // The renderer still sends minimal frame data when display lock blocks the
  // iframe subtree, and browser conversion requires a positive line height.
  EXPECT_GT(iframe_data.frame_data().default_line_height_px(), 0);

  // Children should be empty due to display lock blocking traversal.
  EXPECT_EQ(iframe.children_nodes().size(), 0);
}

// Tests that iframes inside a display-locked ancestor are omitted.
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       AIPageContentDisplayLockedAncestorOfIframe) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     https_server()->GetURL("/simple.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents()->GetPrimaryMainFrame(),
      "document.body.innerHTML = '<div style=\"content-visibility: hidden\">"
      "<iframe srcdoc=\"<div>hidden iframe text</div>\"></iframe></div>';"));

  // Ensure visuals are updated.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  LoadData(GetActionableAIPageContentOptions());

  const auto& root_node = ActionableContentRootNode();
  // The div itself is included because visibility is visible.
  ASSERT_EQ(root_node.children_nodes().size(), 1u);

  const auto& div = root_node.children_nodes()[0];
  EXPECT_EQ(div.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  // The div should have no children because it is display-locked and returns
  // early in WalkChildren.
  EXPECT_EQ(div.children_nodes().size(), 0);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       LocalIframeRootGeometry) {
  LoadPage(https_server()->GetURL("a.com", "/open_popup_iframe.html"),
           GetActionableAIPageContentOptions());

  const auto& iframe_node = ActionableContentRootNode().children_nodes()[0];
  const auto& geometry =
      iframe_node.children_nodes()[0].content_attributes().geometry();
  AssertRectsEqual(geometry.visible_bounding_box(),
                   gfx::Rect(100, 100, 200, 300));
  AssertRectsEqual(geometry.outer_bounding_box(),
                   gfx::Rect(100, 100, 200, 300));
}

class PageContentProtoProviderBrowserTestNoTimeouts
    : public PageContentProtoProviderBrowserTest {
 public:
  PageContentProtoProviderBrowserTestNoTimeouts() {
    // Disable timeouts so these tests only pass when APC handles the lost
    // renderer response. A timeout would mask the fallback path under test.
    feature_list_.InitWithFeatures(
        /* enabled_features= */ {},
        /* disabled_features= */ {
            features::kGetAIPageContentMainFrameTimeoutEnabled,
            features::kGetAIPageContentSubframeTimeoutEnabled});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    PageContentProtoProviderBrowserTest::SetUpCommandLine(command_line);
    content::IsolateAllSitesForTesting(command_line);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestNoTimeouts,
                       MainFrameMojoDisconnect) {
  LoadPage(https_server()->GetURL("/simple.html"), /*options=*/nullptr);

  base::HistogramTester histogram_tester;

  // Hold the main-frame APC response so the request is still pending when the
  // pipe closes.
  NoResponseAIPageContentAgent no_response_agent(
      web_contents()->GetPrimaryMainFrame());

  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // Drop the response after the browser has installed its default callback.
  no_response_agent.WaitForRequest();
  no_response_agent.Disconnect();

  // Closing the pipe runs the wrapped Mojo callback with nullptr, then the
  // browser-side GetAIPageContent callback reports main-frame failure.
  loading_run_loop.Run();

  // A missing main-frame APC response makes the whole extraction fail.
  EXPECT_FALSE(has_page_content());
  histogram_tester.ExpectUniqueSample(
      kAIPageContentExtractionStatusHistogram,
      AIPageContentExtractionStatus::
          kMainFrameEmptyOrDisconnectedRendererResponse,
      1);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       ExtractionStatusSuccessAndMainFrameNotLive) {
  base::HistogramTester histogram_tester;
  LoadPage(https_server()->GetURL("/simple.html"));
  histogram_tester.ExpectUniqueSample(
      kAIPageContentExtractionStatusHistogram,
      AIPageContentExtractionStatus::kSuccess, 1);

  content::RenderProcessHost* child_process =
      web_contents()->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher crash_observer(
      child_process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  ASSERT_TRUE(child_process->Shutdown(0));
  crash_observer.Wait();

  base::test::TestFuture<AIPageContentResultOrError> future;
  GetAIPageContent(web_contents(), GetAIPageContentOptions(),
                   future.GetCallback());
  ASSERT_TRUE(future.Wait());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error().status,
            AIPageContentExtractionStatus::kMainFrameNotLive);
  histogram_tester.ExpectBucketCount(
      kAIPageContentExtractionStatusHistogram,
      AIPageContentExtractionStatus::kMainFrameNotLive, 1);
  histogram_tester.ExpectTotalCount(kAIPageContentExtractionStatusHistogram, 2);
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestNoTimeouts,
                       MainFrameRendererCrashWithPendingRequest) {
  LoadPage(https_server()->GetURL("/simple.html"), /*options=*/nullptr);

  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  content::RenderProcessHost* child_process = main_frame->GetProcess();

  // The title is the browser-side signal that the renderer's spin task started.
  content::TitleWatcher title_watcher(web_contents(), u"BLOCKED");
  content::ExecuteScriptAsync(main_frame, R"JS(
    setTimeout(() => {
      document.title = 'BLOCKED';

      // Keep the renderer from reading the APC Mojo request. This makes the
      // browser observe renderer shutdown, not a real APC response.
      while (true) {}
    }, 0);
  )JS");
  EXPECT_EQ(u"BLOCKED", title_watcher.WaitAndGetTitle());

  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // The request has been posted to the renderer. Forcing the blocked process to
  // exit should close the Mojo pipe and invoke APC's default failure callback.
  content::RenderProcessHostWatcher crash_observer(
      child_process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  ASSERT_TRUE(child_process->Shutdown(0));
  crash_observer.Wait();

  // Renderer exit closes the pipe. The wrapped Mojo callback runs with nullptr,
  // then the browser-side GetAIPageContent callback reports main-frame failure.
  loading_run_loop.Run();

  // A crashed main renderer makes the whole extraction fail.
  EXPECT_FALSE(has_page_content());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTestNoTimeouts,
                       SubframeMojoDisconnect) {
  LoadPage(https_server()->GetURL("/iframe_cross_site.html"),
           /*options=*/nullptr);

  // Hold the second child frame so the first child can still return content.
  content::RenderFrameHost* child_frame_2 =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(child_frame_2);
  NoResponseAIPageContentAgent no_response_agent(child_frame_2);

  base::RunLoop loading_run_loop;
  LoadData(GetActionableAIPageContentOptions(), loading_run_loop.QuitClosure());

  // Drop only the second child response, matching an OOPIF pipe disconnect.
  no_response_agent.WaitForRequest();
  no_response_agent.Disconnect();
  loading_run_loop.Run();

  // The main frame still returns content; only the lost child frame is
  // represented with default iframe data.
  EXPECT_TRUE(has_page_content());

  const auto& root_node = ActionableContentRootNode();
  EXPECT_EQ(root_node.children_nodes().size(), 3);

  const auto& b_frame = root_node.children_nodes()[0];
  EXPECT_EQ(b_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& b_frame_data = b_frame.content_attributes().iframe_data();
  AssertValidOrigin(b_frame_data.frame_data().security_origin(),
                    ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0)
                        ->GetLastCommittedOrigin());
  EXPECT_FALSE(b_frame.content_attributes().is_ad_related());

  AssertIsTextNode(root_node.children_nodes()[1], " ");

  const auto& c_frame = root_node.children_nodes()[2];
  EXPECT_EQ(c_frame.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  // We didn't wait for the frame to respond, so the iframe data is defaulted.
  const auto& c_frame_data = c_frame.content_attributes().iframe_data();
  EXPECT_FALSE(c_frame_data.frame_data().has_security_origin());
  EXPECT_EQ(c_frame.children_nodes_size(), 0);
  EXPECT_FALSE(c_frame.content_attributes().is_ad_related());
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       DuplicationMetrics) {
  base::HistogramTester tester;

  LoadPage(https_server()->GetURL("a.com", "/simple.html"), nullptr);

  constexpr char kConcurrencyMetric[] =
      "OptimizationGuide.AIPageContent.ExtractionConcurrency";
  constexpr char kActiveCountMetric[] =
      "OptimizationGuide.AIPageContent.ActiveRequestCount";
  constexpr char kTimeSinceLastMetric[] =
      "OptimizationGuide.AIPageContent.TimeSinceLastExtraction";

  // 1. Verify kNoActiveExtraction and 0 active count on first request
  {
    base::test::TestFuture<AIPageContentResultOrError> future;
    GetAIPageContent(web_contents(), GetAIPageContentOptions(),
                     future.GetCallback());
    EXPECT_TRUE(future.Wait());
    tester.ExpectUniqueSample(kConcurrencyMetric, 0,
                              1);  // kNoActiveExtraction = 0
    tester.ExpectUniqueSample(kActiveCountMetric, 0, 1);
  }

  // 2. Verify TimeSinceLastExtraction on subsequent request
  {
    base::test::TestFuture<AIPageContentResultOrError> future;
    GetAIPageContent(web_contents(), GetAIPageContentOptions(),
                     future.GetCallback());
    EXPECT_TRUE(future.Wait());
    tester.ExpectTotalCount(kTimeSinceLastMetric, 1);
  }

  // 3. Verify concurrency detection on simultaneous requests
  {
    base::test::TestFuture<AIPageContentResultOrError> future1;
    base::test::TestFuture<AIPageContentResultOrError> future2;
    GetAIPageContent(web_contents(), GetAIPageContentOptions(),
                     future1.GetCallback());
    GetAIPageContent(web_contents(), GetAIPageContentOptions(),
                     future2.GetCallback());
    EXPECT_TRUE(future1.Wait());
    EXPECT_TRUE(future2.Wait());

    // Expect overall 4 extractions:
    // - 1st: kNoActiveExtraction (Active count = 0)
    // - 2nd: kNoActiveExtraction (Active count = 0)
    // - 3rd (from parallel): kNoActiveExtraction (Active count = 0)
    // - 4th (from parallel): kActiveExtractionWithMatchingOptions (Active count
    // = 1)
    tester.ExpectBucketCount(kConcurrencyMetric, 0,
                             3);  // kNoActiveExtraction = 0
    tester.ExpectBucketCount(kConcurrencyMetric, 1,
                             1);  // kActiveExtractionWithMatchingOptions = 1
    tester.ExpectBucketCount(kActiveCountMetric, 0, 3);
    tester.ExpectBucketCount(kActiveCountMetric, 1, 1);
  }
}

IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest, NavigationMetrics) {
  base::HistogramTester tester;
  // Disable BackForwardCache so that the Page object is destroyed when
  // navigating away, which immediately flushes destructor-based metrics
  // like `ExtractionsPerPage`.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  constexpr char kBetweenNavsMetric[] =
      "OptimizationGuide.AIPageContent.ExtractionsBetweenNavigations";
  constexpr char kPerPageMetric[] =
      "OptimizationGuide.AIPageContent.ExtractionsPerPage";

  // LoadPage automatically triggers 1 extraction.
  LoadPage(https_server()->GetURL("a.com", "/simple.html"));

  // Same-document navigation flushes the first segment (1 extraction).
  GURL same_doc_url = https_server()->GetURL("a.com", "/simple.html#hash");
  content::NavigateToURLBlockUntilNavigationsComplete(web_contents(),
                                                      same_doc_url, 1);
  tester.ExpectUniqueSample(kBetweenNavsMetric, 1, 1);

  // Run 2 more extractions in this new same-doc segment.
  LoadData();
  LoadData();

  // Cross-document navigation destroys the Page, flushing:
  // 1. The remaining segment metric (2 extractions).
  // 2. The total cumulative page extractions (3 extractions).
  LoadPage(https_server()->GetURL("a.com", "/relative_path.html"), nullptr);

  tester.ExpectBucketCount(kBetweenNavsMetric, 1, 1);
  tester.ExpectBucketCount(kBetweenNavsMetric, 2, 1);
  tester.ExpectTotalCount(kBetweenNavsMetric, 2);

  tester.ExpectUniqueSample(kPerPageMetric, 3, 1);
}

// Popups may be rendered as native OS-level widgets on Android and Apple OSs.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_APPLE)
IN_PROC_BROWSER_TEST_F(PageContentProtoProviderBrowserTest,
                       HiddenPopupsIgnored) {
  LoadPage(https_server()->GetURL("/open_popup.html"));

  content::ShowPopupWidgetWaiter new_popup_waiter(
      web_contents(), web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.getElementById('select_input').showPicker();"));
  new_popup_waiter.Wait();

  // Verify initially that the popup is detected since it's showing.
  LoadData(GetActionableAIPageContentOptions());
  ASSERT_TRUE(page_content().has_popup_window());

  // Hide the web contents to simulate hiding the popup and verify it is no
  // longer verified/allowed as a popup.
  web_contents()->WasHidden();

  LoadData(GetActionableAIPageContentOptions());
  EXPECT_FALSE(page_content().has_popup_window());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_APPLE)

}  // namespace

}  // namespace optimization_guide
