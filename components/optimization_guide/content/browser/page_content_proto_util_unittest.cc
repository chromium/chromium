// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/content/browser/page_content_proto_util.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "components/optimization_guide/content/browser/mock_autofill_annotations_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-shared.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

namespace optimization_guide {
namespace {

using optimization_guide::TargetNodeInfo;
using optimization_guide::proto::AnnotatedPageContent;
using optimization_guide::proto::ContentAttributes;
using optimization_guide::proto::ContentNode;
using optimization_guide::proto::Coordinate;
using optimization_guide::proto::DocumentIdentifier;

constexpr uint32_t kTestDefaultLineHeightPx = 16;

SkColor MakeRgbColor(uint8_t r, uint8_t g, uint8_t b) {
  return SkColorSetRGB(r, g, b);
}

blink::mojom::AIPageContentNodePtr CreateContentNode(
    blink::mojom::AIPageContentAttributeType type) {
  auto content_node = blink::mojom::AIPageContentNode::New();
  content_node->content_attributes =
      blink::mojom::AIPageContentAttributes::New();
  auto& attributes = *content_node->content_attributes;
  attributes.attribute_type = type;
  return content_node;
}

blink::mojom::AIPageContentFrameDataPtr MakeFrameDataForTest() {
  auto frame_data = blink::mojom::AIPageContentFrameData::New();
  frame_data->frame_interaction_info =
      blink::mojom::AIPageContentFrameInteractionInfo::New();
  // Test Mojo payloads should satisfy the same positive-value contract as
  // renderer-produced frame data.
  frame_data->default_line_height_px = kTestDefaultLineHeightPx;
  return frame_data;
}

blink::mojom::AIPageContentPtr CreatePageContent() {
  blink::mojom::AIPageContentPtr page_content =
      blink::mojom::AIPageContent::New();
  page_content->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  page_content->frame_data = MakeFrameDataForTest();
  page_content->frame_data->title = "Page Title";
  return page_content;
}

optimization_guide::proto::MediaData CreateMediaData() {
  optimization_guide::proto::MediaData media_data;
  media_data.set_media_data_type(
      optimization_guide::proto::MediaDataType::MEDIA_DATA_TYPE_AUDIO);
  media_data.set_duration_milliseconds(10000);
  media_data.add_transcripts()->set_text("transcript");
  return media_data;
}

blink::mojom::AIPageContentNodePtr CreateTextNode(
    std::string text,
    blink::mojom::AIPageContentTextSize text_size,
    bool has_emphasis,
    unsigned int color,
    bool preserves_whitespace = false) {
  auto text_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  text_node->content_attributes->text_info->text_content = text;
  text_node->content_attributes->text_info->text_style =
      blink::mojom::AIPageContentTextStyle::New();
  text_node->content_attributes->text_info->text_style->text_size = text_size;
  text_node->content_attributes->text_info->text_style->has_emphasis =
      has_emphasis;
  text_node->content_attributes->text_info->text_style->color = color;
  text_node->content_attributes->text_info->text_style->preserves_whitespace =
      preserves_whitespace;
  return text_node;
}

content::GlobalRenderFrameHostToken CreateFrameToken() {
  static int next_child_id = 1;

  content::GlobalRenderFrameHostToken frame_token;
  frame_token.child_id = next_child_id++;
  return frame_token;
}

base::expected<void, AIPageContentError>
ConvertAIPageContentToProtoWithOptions(
    blink::mojom::AIPageContentPtr& root_content,
    AIPageContentResult& page_content,
    blink::mojom::AIPageContentOptionsPtr options,
    const std::optional<GURL>& main_frame_url = {},
    std::optional<content::GlobalRenderFrameHostToken>
        main_frame_token_override = std::nullopt) {
  auto main_frame_token =
      main_frame_token_override.value_or(CreateFrameToken());
  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  const GURL main_url = main_frame_url.value_or(GURL("https://example.com"));

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token;
          render_frame_info.source_origin = url::Origin::Create(main_url);
          render_frame_info.url = main_url;
          render_frame_info.serialized_server_token =
              main_frame_token.frame_token.ToString();
          render_frame_info.media_data = CreateMediaData();
          return render_frame_info;
        }
        return std::nullopt;
      });
  FrameTokenSet frame_token_set;
  return ConvertAIPageContentToProto(std::move(options), main_frame_token,
                                     page_content_map, get_render_frame_info,
                                     frame_token_set, page_content);
}

base::expected<void, AIPageContentError> ConvertAIPageContentToProto(
    blink::mojom::AIPageContentPtr& root_content,
    AIPageContentResult& page_content,
    const std::optional<GURL>& main_frame_url = {},
    std::optional<content::GlobalRenderFrameHostToken>
        main_frame_token_override = std::nullopt,
    blink::mojom::AIPageContentMode mode =
        blink::mojom::AIPageContentMode::kDefault) {
  auto options = blink::mojom::AIPageContentOptions::New();
  options->mode = mode;
  return ConvertAIPageContentToProtoWithOptions(
      root_content, page_content, std::move(options), main_frame_url,
      main_frame_token_override);
}

void CheckTextNodeProto(const proto::ContentNode& node_proto,
                        std::string text,
                        optimization_guide::proto::TextSize text_size,
                        bool has_emphasis,
                        unsigned int color) {
  EXPECT_EQ(node_proto.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  const auto& text_data = node_proto.content_attributes().text_data();
  EXPECT_EQ(text_data.text_content(), text);
  EXPECT_EQ(text_data.text_style().text_size(), text_size);
  EXPECT_EQ(text_data.text_style().has_emphasis(), has_emphasis);
  EXPECT_EQ(text_data.text_style().color(), color);
}

void AssertValidOrigin(
    const optimization_guide::proto::SecurityOrigin& proto_origin,
    const url::Origin& expected) {
  EXPECT_EQ(proto_origin.opaque(), expected.opaque());

  url::Origin actual = url::Origin::Create(GURL(proto_origin.value()));
  EXPECT_TRUE(actual.IsSameOriginWith(expected))
      << "actual: " << actual << ", expected: " << expected;
}

class PageContentProtoUtilTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

class PageContentProtoUtilTestWithWebContents
    : public PageContentProtoUtilTest {
 public:
  void SetUp() override {
    PageContentProtoUtilTest::SetUp();
    browser_context_ = std::make_unique<content::TestBrowserContext>();
    content::WebContents::CreateParams create_params(browser_context_.get());
    web_contents_ = std::unique_ptr<content::TestWebContents>(
        content::TestWebContents::Create(create_params));
    web_contents_->NavigateAndCommit(GURL("https://example.com"));

    content::RenderFrameHost* main_rfh = web_contents_->GetPrimaryMainFrame();
    main_frame_token_ = main_rfh->GetGlobalFrameToken();

    content::RenderWidgetHostView* rwhv =
        web_contents_->GetRenderWidgetHostView();
    if (rwhv) {
      rwhv->SetBounds(gfx::Rect(0, 0, 800, 600));
    }
  }

  void TearDown() override {
    web_contents_.reset();
    browser_context_.reset();
    PageContentProtoUtilTest::TearDown();
  }

 protected:
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::TestWebContents> web_contents_;
  content::GlobalRenderFrameHostToken main_frame_token_;
};

TEST_F(PageContentProtoUtilTest, IframeNodeWithNoData) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token;
          render_frame_info.source_origin =
              url::Origin::Create(GURL("https://example.com"));
          render_frame_info.url = GURL("https://example.com");
          render_frame_info.serialized_server_token =
              main_frame_token.frame_token.ToString();
          return render_frame_info;
        }
        NOTREACHED();
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_THAT(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kMissingIframeData,
                  "iframe missing iframe_data"}));
}

class PageContentProtoUtilTestIframeSilentFail
    : public PageContentProtoUtilTest,
      public testing::WithParamInterface<bool> {
 public:
  PageContentProtoUtilTestIframeSilentFail() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          blink::features::kAIPageContentMissingSubframesFailSilently);
    } else {
      feature_list_.InitAndDisableFeature(
          blink::features::kAIPageContentMissingSubframesFailSilently);
    }
  }
  virtual ~PageContentProtoUtilTestIframeSilentFail() = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(PageContentProtoUtilTestIframeSilentFail, IframeDestroyed) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  auto iframe_token = CreateFrameToken();
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;
  root_content->root_node->children_nodes.back()
      ->content_attributes->iframe_data = std::move(iframe_data);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  std::optional<blink::FrameToken> query_token;
  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token;
          render_frame_info.source_origin =
              url::Origin::Create(GURL("https://example.com"));
          render_frame_info.url = GURL("https://example.com");
          render_frame_info.serialized_server_token =
              main_frame_token.frame_token.ToString();
          return render_frame_info;
        }
        query_token = token;
        return std::nullopt;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  base::expected<void, AIPageContentError> returned =
      ConvertAIPageContentToProto(blink::mojom::AIPageContentOptions::New(),
                                  main_frame_token, page_content_map,
                                  get_render_frame_info, frame_token_set,
                                  page_content);
  if (GetParam()) {
    EXPECT_TRUE(returned.has_value());
  } else {
    EXPECT_THAT(returned,
                base::test::ErrorIs(AIPageContentError{
                    AIPageContentExtractionStatus::kSubframeTornDown,
                    "could not find render_frame_info for iframe"}));
  }
  ASSERT_TRUE(query_token.has_value());
  EXPECT_EQ(iframe_token.frame_token, *query_token);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoUtilTestIframeSilentFail,
                         testing::Bool());

TEST_F(PageContentProtoUtilTest, WhitespaceFlags) {
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateTextNode("  pre", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0),
                     /*preserves_whitespace=*/true));
  root_content->root_node->children_nodes.emplace_back(
      CreateTextNode("normal", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0),
                     /*preserves_whitespace=*/false));

  AIPageContentResult page_content;
  ASSERT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);
  const auto& pre_style = page_content.proto.root_node()
                              .children_nodes(0)
                              .content_attributes()
                              .text_data()
                              .text_style();
  EXPECT_TRUE(pre_style.has_preserves_whitespace());
  EXPECT_TRUE(pre_style.preserves_whitespace());
  const auto& normal_style = page_content.proto.root_node()
                                 .children_nodes(1)
                                 .content_attributes()
                                 .text_data()
                                 .text_style();
  EXPECT_FALSE(normal_style.has_preserves_whitespace());
  EXPECT_FALSE(normal_style.preserves_whitespace());
  EXPECT_FALSE(page_content.proto.has_emits_rendered_whitespace());

  auto rendered_root = CreatePageContent();
  rendered_root->emits_rendered_whitespace = true;
  AIPageContentResult rendered_page_content;
  ASSERT_TRUE(ConvertAIPageContentToProto(rendered_root, rendered_page_content)
                  .has_value());
  EXPECT_TRUE(rendered_page_content.proto.has_emits_rendered_whitespace());
  EXPECT_TRUE(rendered_page_content.proto.emits_rendered_whitespace());
}

TEST_F(PageContentProtoUtilTest, Basic) {
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateTextNode("text", blink::mojom::AIPageContentTextSize::kXS,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0)));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
}

TEST_F(PageContentProtoUtilTest, ConvertTextInfo) {
  auto root_content = CreatePageContent();
  auto xs_black_text_node =
      CreateTextNode("XS text", blink::mojom::AIPageContentTextSize::kXS,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0));
  auto s_red_text_node =
      CreateTextNode("S text", blink::mojom::AIPageContentTextSize::kS,
                     /*has_emphasis=*/true, MakeRgbColor(255, 0, 0));
  auto m_green_text_node =
      CreateTextNode("M text", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 255, 0));
  auto l_blue_text_node =
      CreateTextNode("L text", blink::mojom::AIPageContentTextSize::kL,
                     /*has_emphasis=*/true, MakeRgbColor(0, 0, 255));
  auto xl_white_text_node =
      CreateTextNode("XL text", blink::mojom::AIPageContentTextSize::kXL,
                     /*has_emphasis=*/false, MakeRgbColor(255, 255, 255));
  root_content->root_node->children_nodes.emplace_back(
      std::move(xs_black_text_node));
  root_content->root_node->children_nodes.emplace_back(
      std::move(s_red_text_node));
  root_content->root_node->children_nodes.emplace_back(
      std::move(m_green_text_node));
  root_content->root_node->children_nodes.emplace_back(
      std::move(l_blue_text_node));
  root_content->root_node->children_nodes.emplace_back(
      std::move(xl_white_text_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 5);

  CheckTextNodeProto(page_content.proto.root_node().children_nodes(0),
                     "XS text", optimization_guide::proto::TEXT_SIZE_XS,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0));
  CheckTextNodeProto(page_content.proto.root_node().children_nodes(1), "S text",
                     optimization_guide::proto::TEXT_SIZE_S,
                     /*has_emphasis=*/true, MakeRgbColor(255, 0, 0));
  CheckTextNodeProto(page_content.proto.root_node().children_nodes(2), "M text",
                     optimization_guide::proto::TEXT_SIZE_M_DEFAULT,
                     /*has_emphasis=*/false, MakeRgbColor(0, 255, 0));
  CheckTextNodeProto(page_content.proto.root_node().children_nodes(3), "L text",
                     optimization_guide::proto::TEXT_SIZE_L,
                     /*has_emphasis=*/true, MakeRgbColor(0, 0, 255));
  CheckTextNodeProto(page_content.proto.root_node().children_nodes(4),
                     "XL text", optimization_guide::proto::TEXT_SIZE_XL,
                     /*has_emphasis=*/false, MakeRgbColor(255, 255, 255));
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Text) {
  auto root_content = CreatePageContent();
  auto text_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node->content_attributes->image_info =
      blink::mojom::AIPageContentImageInfo::New();
  root_content->root_node->children_nodes.emplace_back(std::move(text_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "image_info present, but node isn't kImage"}));
}

TEST_F(PageContentProtoUtilTest, ConvertImageInfo) {
  auto root_content = CreatePageContent();
  auto image_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kImage);
  image_node->content_attributes->is_ad_related = true;
  image_node->content_attributes->image_info =
      blink::mojom::AIPageContentImageInfo::New();
  image_node->content_attributes->image_info->image_caption = "image caption";
  const auto expected_url = GURL("https://example.com/image.png");
  const auto expected_origin = url::Origin::Create(expected_url);
  image_node->content_attributes->image_info->source_origin = expected_origin;
  image_node->content_attributes->image_info->url = expected_url;
  image_node->content_attributes->image_info->has_c2pa_manifest = true;
  root_content->root_node->children_nodes.emplace_back(std::move(image_node));

  auto image_node_without_c2pa =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kImage);
  image_node_without_c2pa->content_attributes->image_info =
      blink::mojom::AIPageContentImageInfo::New();
  root_content->root_node->children_nodes.emplace_back(
      std::move(image_node_without_c2pa));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);

  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE);
  EXPECT_TRUE(page_content.proto.root_node()
                  .children_nodes(0)
                  .content_attributes()
                  .is_ad_related());
  const auto& image_data = page_content.proto.root_node()
                               .children_nodes(0)
                               .content_attributes()
                               .image_data();
  EXPECT_EQ(image_data.image_caption(), "image caption");
  AssertValidOrigin(image_data.security_origin(), expected_origin);
  EXPECT_EQ(image_data.url(), expected_url.spec());
  EXPECT_TRUE(image_data.has_has_c2pa_manifest());
  EXPECT_TRUE(image_data.has_c2pa_manifest());

  const auto& image_data_without_c2pa = page_content.proto.root_node()
                                            .children_nodes(1)
                                            .content_attributes()
                                            .image_data();
  EXPECT_FALSE(image_data_without_c2pa.has_has_c2pa_manifest());
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Image) {
  auto root_content = CreatePageContent();
  auto image_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kImage);
  image_node->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  root_content->root_node->children_nodes.emplace_back(std::move(image_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "text_info present, but node isn't kText"}));
}

TEST_F(PageContentProtoUtilTest, ConvertVideoData) {
  auto root_content = CreatePageContent();
  auto video_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kVideo);
  video_node->content_attributes->video_data =
      blink::mojom::AIPageContentVideoData::New();
  const auto expected_origin = url::Origin::Create(GURL("https://example.com"));
  const auto expected_url = GURL("https://example.com/video.mp4");
  video_node->content_attributes->video_data->source_origin = expected_origin;
  video_node->content_attributes->video_data->url = expected_url;
  root_content->root_node->children_nodes.emplace_back(std::move(video_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);

  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_VIDEO);
  const auto& video_data = page_content.proto.root_node()
                               .children_nodes(0)
                               .content_attributes()
                               .video_data();
  EXPECT_EQ(video_data.url(), expected_url.spec());
  AssertValidOrigin(video_data.security_origin(), expected_origin);
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Video) {
  auto root_content = CreatePageContent();
  auto video_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kVideo);
  video_node->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  root_content->root_node->children_nodes.emplace_back(std::move(video_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "text_info present, but node isn't kText"}));
}

TEST_F(PageContentProtoUtilTest, ConvertAnchorData) {
  auto root_content = CreatePageContent();
  auto anchor_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kAnchor);
  anchor_node->content_attributes->anchor_data =
      blink::mojom::AIPageContentAnchorData::New();
  anchor_node->content_attributes->anchor_data->url =
      GURL("https://example.com/anchor");
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationUnknown);
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationNoReferrer);
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationNoOpener);
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationOpener);
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationPrivacyPolicy);
  anchor_node->content_attributes->anchor_data->rel.push_back(
      blink::mojom::AIPageContentAnchorRel::kRelationTermsOfService);
  root_content->root_node->children_nodes.emplace_back(std::move(anchor_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  const auto& anchor_data = page_content.proto.root_node()
                                .children_nodes(0)
                                .content_attributes()
                                .anchor_data();
  EXPECT_EQ(anchor_data.url(), GURL("https://example.com/anchor"));
  EXPECT_EQ(anchor_data.rel_size(), 6);
  EXPECT_EQ(anchor_data.rel(0), optimization_guide::proto::ANCHOR_REL_UNKNOWN);
  EXPECT_EQ(anchor_data.rel(1),
            optimization_guide::proto::ANCHOR_REL_NO_REFERRER);
  EXPECT_EQ(anchor_data.rel(2),
            optimization_guide::proto::ANCHOR_REL_NO_OPENER);
  EXPECT_EQ(anchor_data.rel(3), optimization_guide::proto::ANCHOR_REL_OPENER);
  EXPECT_EQ(anchor_data.rel(4),
            optimization_guide::proto::ANCHOR_REL_PRIVACY_POLICY);
  EXPECT_EQ(anchor_data.rel(5),
            optimization_guide::proto::ANCHOR_REL_TERMS_OF_SERVICE);
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Anchor) {
  auto root_content = CreatePageContent();
  auto anchor_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kAnchor);
  anchor_node->content_attributes->table_data =
      blink::mojom::AIPageContentTableData::New();
  root_content->root_node->children_nodes.emplace_back(std::move(anchor_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "table_data present, but node isn't kTable"}));
}

TEST_F(PageContentProtoUtilTest, TitleSet) {
  auto root_content = CreatePageContent();

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  EXPECT_EQ("Page Title", page_content.proto.main_frame_data().title());
}

TEST_F(PageContentProtoUtilTest, MainFrameUrlSet) {
  constexpr std::string_view kCases[] = {"https://example.com",
                                         "http://example.com", "about:blank"};
  for (const auto url : kCases) {
    SCOPED_TRACE(url);
    const GURL gurl(url);

    auto root_content = CreatePageContent();

    AIPageContentResult page_content;
    EXPECT_TRUE(ConvertAIPageContentToProto(root_content, page_content, gurl)
                    .has_value());
    EXPECT_TRUE(page_content.proto.main_frame_data().has_url());
    EXPECT_EQ(gurl, page_content.proto.main_frame_data().url());
  }
}

TEST_F(PageContentProtoUtilTest, MainFrameDataUrlSet) {
  const GURL data_url("data:text/plain,Hello");

  auto root_content = CreatePageContent();

  AIPageContentResult page_content;
  EXPECT_TRUE(ConvertAIPageContentToProto(root_content, page_content, data_url)
                  .has_value());
  EXPECT_TRUE(page_content.proto.main_frame_data().has_url());
  EXPECT_EQ("data:", page_content.proto.main_frame_data().url());
}

TEST_F(PageContentProtoUtilTest, MainFrameDefaultLineHeightSet) {
  auto root_content = CreatePageContent();
  // Use a non-default value so the test proves the frame Mojo field is copied.
  root_content->frame_data->default_line_height_px = 24u;

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  // The proto owns the line height on FrameData, not per form control.
  EXPECT_TRUE(
      page_content.proto.main_frame_data().has_default_line_height_px());
  EXPECT_EQ(24u, page_content.proto.main_frame_data().default_line_height_px());
}

TEST_F(PageContentProtoUtilTest, MediaDataSet) {
  auto root_content = CreatePageContent();

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  EXPECT_TRUE(page_content.proto.main_frame_data().has_media_data());

  EXPECT_EQ(page_content.metadata->frame_metadata.size(), 1u);
  bool found_meta_tag = false;
  for (const auto& meta_tag :
       page_content.metadata->frame_metadata[0]->meta_tags) {
    if (meta_tag->name == "has_media_transcripts") {
      EXPECT_EQ(meta_tag->content, "true");
      found_meta_tag = true;
    }
  }
  EXPECT_TRUE(found_meta_tag);
}

TEST_F(PageContentProtoUtilTest, ConvertTableData) {
  auto root_content = CreatePageContent();
  auto table_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTable);
  table_node->content_attributes->table_data =
      blink::mojom::AIPageContentTableData::New();
  table_node->content_attributes->table_data->table_name = "table name";
  root_content->root_node->children_nodes.emplace_back(std::move(table_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);
  const auto& table_data = page_content.proto.root_node()
                               .children_nodes(0)
                               .content_attributes()
                               .table_data();
  EXPECT_EQ(table_data.table_name(), "table name");
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Table) {
  auto root_content = CreatePageContent();
  auto table_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTable);
  table_node->content_attributes->anchor_data =
      blink::mojom::AIPageContentAnchorData::New();
  root_content->root_node->children_nodes.emplace_back(std::move(table_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "anchor_data present, but node isn't kAnchor"}));
}

TEST_F(PageContentProtoUtilTest, ConvertTableRowData) {
  auto root_content = CreatePageContent();
  auto header_row_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTableRow);
  header_row_node->content_attributes->table_row_data =
      blink::mojom::AIPageContentTableRowData::New();
  header_row_node->content_attributes->table_row_data->row_type =
      blink::mojom::AIPageContentTableRowType::kHeader;
  root_content->root_node->children_nodes.emplace_back(
      std::move(header_row_node));
  auto body_row_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTableRow);
  body_row_node->content_attributes->table_row_data =
      blink::mojom::AIPageContentTableRowData::New();
  body_row_node->content_attributes->table_row_data->row_type =
      blink::mojom::AIPageContentTableRowType::kBody;
  root_content->root_node->children_nodes.emplace_back(
      std::move(body_row_node));
  auto footer_row_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTableRow);
  footer_row_node->content_attributes->table_row_data =
      blink::mojom::AIPageContentTableRowData::New();
  footer_row_node->content_attributes->table_row_data->row_type =
      blink::mojom::AIPageContentTableRowType::kFooter;
  root_content->root_node->children_nodes.emplace_back(
      std::move(footer_row_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 3);
  const auto& header_row_attributes =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  const auto& body_row_attributes =
      page_content.proto.root_node().children_nodes(1).content_attributes();
  const auto& footer_row_attributes =
      page_content.proto.root_node().children_nodes(2).content_attributes();
  EXPECT_EQ(header_row_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(body_row_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(footer_row_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(header_row_attributes.table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_HEADER);
  EXPECT_EQ(body_row_attributes.table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_BODY);
  EXPECT_EQ(footer_row_attributes.table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_FOOTER);
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_TableRow) {
  auto root_content = CreatePageContent();
  auto table_row_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kTableRow);
  table_row_node->content_attributes->form_data =
      blink::mojom::AIPageContentFormData::New();
  root_content->root_node->children_nodes.emplace_back(
      std::move(table_row_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "form_data present, but node isn't kForm"}));
}

TEST_F(PageContentProtoUtilTest, ConvertIframeData) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  auto iframe_token = CreateFrameToken();
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;
  auto frame_data = MakeFrameDataForTest();
  frame_data->frame_interaction_info->selection =
      blink::mojom::AIPageContentSelection::New();
  frame_data->frame_interaction_info->selection->selected_text =
      "selected text";
  frame_data->frame_interaction_info->selection->start_dom_node_id = 1;
  frame_data->frame_interaction_info->selection->end_dom_node_id = 2;
  frame_data->frame_interaction_info->selection->start_offset = 3;
  frame_data->frame_interaction_info->selection->end_offset = 4;
  frame_data->frame_interaction_info->focused_dom_node_id = 1;
  frame_data->frame_interaction_info->accessibility_focused_dom_node_id = 2;
  iframe_data->content =
      blink::mojom::AIPageContentIframeContent::NewLocalFrameData(
          std::move(frame_data));

  auto& iframe_node = root_content->root_node->children_nodes.back();
  iframe_node->content_attributes->is_ad_related = true;
  iframe_node->content_attributes->iframe_data = std::move(iframe_data);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  std::optional<blink::FrameToken> query_token;
  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        query_token = token;
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token.frame_token) {
          render_frame_info.global_frame_token = main_frame_token;
        } else {
          render_frame_info.global_frame_token = iframe_token;
          render_frame_info.media_data = CreateMediaData();
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token =
            main_frame_token.frame_token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  auto result = ConvertAIPageContentToProto(
      blink::mojom::AIPageContentOptions::New(), main_frame_token,
      page_content_map, get_render_frame_info, frame_token_set, page_content);
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(query_token.has_value());
  EXPECT_EQ(iframe_token.frame_token, *query_token);

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_TRUE(page_content.proto.root_node()
                  .children_nodes(0)
                  .content_attributes()
                  .is_ad_related());
  const auto& proto_iframe_data = page_content.proto.root_node()
                                      .children_nodes(0)
                                      .content_attributes()
                                      .iframe_data();
  const auto& frame_interaction_info =
      proto_iframe_data.frame_data().frame_interaction_info();
  const auto& selection = frame_interaction_info.selection();
  EXPECT_EQ(selection.selected_text(), "selected text");
  EXPECT_EQ(selection.start_node_id(), 1);
  EXPECT_EQ(selection.end_node_id(), 2);
  EXPECT_EQ(selection.start_offset(), 3);
  EXPECT_EQ(selection.end_offset(), 4);
  EXPECT_EQ(frame_interaction_info.focused_node_id(), 1);
  EXPECT_EQ(frame_interaction_info.accessibility_focused_node_id(), 2);

  EXPECT_FALSE(page_content.proto.main_frame_data().has_media_data());
  EXPECT_TRUE(proto_iframe_data.frame_data().has_media_data());
}

TEST_F(PageContentProtoUtilTest, PasswordRedactionInOrphanFrame) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  // root_content is empty (no children), simulating a compromised main frame
  // renderer.

  auto oopif_token = CreateFrameToken();
  auto oopif_content = CreatePageContent();
  oopif_content->visible_bounding_boxes_for_password_redaction.emplace_back(
      10, 20, 30, 40);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);
  page_content_map[oopif_token] = std::move(oopif_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token.frame_token) {
          render_frame_info.global_frame_token = main_frame_token;
        } else if (token == oopif_token.frame_token) {
          render_frame_info.global_frame_token = oopif_token;
        } else {
          return std::nullopt;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content_result;
  FrameTokenSet frame_token_set;
  auto options = blink::mojom::AIPageContentOptions::New();
  auto result = ConvertAIPageContentToProto(
      std::move(options), main_frame_token, page_content_map,
      get_render_frame_info, frame_token_set, page_content_result);

  ASSERT_TRUE(result.has_value());
  // This currently PASSES because the browser now walks all frames in the map
  // to collect password redaction boxes, even if they are omitted from the
  // main tree.
  EXPECT_EQ(page_content_result.visible_bounding_boxes_for_redaction.size(),
            1u);
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_Form) {
  auto root_content = CreatePageContent();
  auto form_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kForm);
  form_node->content_attributes->table_row_data =
      blink::mojom::AIPageContentTableRowData::New();
  root_content->root_node->children_nodes.emplace_back(std::move(form_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "table_row_data present, but node isn't kTableRow"}));
}

TEST_F(PageContentProtoUtilTest, ConvertGeometry_Default) {
  auto root_content = CreatePageContent();
  auto text_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node->content_attributes->dom_node_id = 1;
  text_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 20, 30, 40);
  text_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(11, 21, 31, 41);
  // Use a non-default value to prove the conversion copies css_position.
  text_node->content_attributes->geometry->css_position =
      blink::mojom::AIPageContentCssPosition::kFixed;
  root_content->root_node->children_nodes.emplace_back(std::move(text_node));

  auto text_node2 =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node2->content_attributes->dom_node_id = 2;
  text_node2->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node2->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(110, 120, 130, 140);
  text_node2->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(111, 121, 131, 141);
  root_content->root_node->children_nodes.emplace_back(std::move(text_node2));

  root_content->frame_data->frame_interaction_info->focused_dom_node_id = 1;
  root_content->frame_data->frame_interaction_info
      ->accessibility_focused_dom_node_id = 1;

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  const auto& geometry = page_content.proto.root_node()
                             .children_nodes(0)
                             .content_attributes()
                             .geometry();
  EXPECT_EQ(geometry.outer_bounding_box().x(), 10);
  EXPECT_EQ(geometry.outer_bounding_box().y(), 20);
  EXPECT_EQ(geometry.outer_bounding_box().width(), 30);
  EXPECT_EQ(geometry.outer_bounding_box().height(), 40);
  EXPECT_EQ(geometry.visible_bounding_box().x(), 11);
  EXPECT_EQ(geometry.visible_bounding_box().y(), 21);
  EXPECT_EQ(geometry.visible_bounding_box().width(), 31);
  EXPECT_EQ(geometry.visible_bounding_box().height(), 41);
  EXPECT_EQ(geometry.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);

  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(1)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  // When in non-actionable mode, geometry is only poluated for the
  // accessibility focused node.
  EXPECT_FALSE(page_content.proto.root_node()
                   .children_nodes(1)
                   .content_attributes()
                   .has_geometry());
}

TEST_F(PageContentProtoUtilTest, ConvertGeometry_ActionableElements) {
  auto root_content = CreatePageContent();
  auto text_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 20, 30, 40);
  text_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(11, 21, 31, 41);
  // Use a non-default value to prove actionable conversion also preserves it.
  text_node->content_attributes->geometry->css_position =
      blink::mojom::AIPageContentCssPosition::kFixed;
  root_content->root_node->children_nodes.emplace_back(std::move(text_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  root_content, page_content, /*main_frame_url=*/std::nullopt,
                  /*main_frame_token_override=*/std::nullopt,
                  blink::mojom::AIPageContentMode::kActionableElements)
                  .has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  const auto& geometry = page_content.proto.root_node()
                             .children_nodes(0)
                             .content_attributes()
                             .geometry();
  EXPECT_EQ(geometry.outer_bounding_box().x(), 10);
  EXPECT_EQ(geometry.outer_bounding_box().y(), 20);
  EXPECT_EQ(geometry.outer_bounding_box().width(), 30);
  EXPECT_EQ(geometry.outer_bounding_box().height(), 40);
  EXPECT_EQ(geometry.visible_bounding_box().x(), 11);
  EXPECT_EQ(geometry.visible_bounding_box().y(), 21);
  EXPECT_EQ(geometry.visible_bounding_box().width(), 31);
  EXPECT_EQ(geometry.visible_bounding_box().height(), 41);
  EXPECT_EQ(geometry.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
}

TEST_F(PageContentProtoUtilTest, ConvertGeometryInIframe) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  auto iframe_token = CreateFrameToken();
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;
  auto frame_data = MakeFrameDataForTest();
  frame_data->frame_interaction_info->focused_dom_node_id = 1;
  frame_data->frame_interaction_info->accessibility_focused_dom_node_id = 1;
  iframe_data->content =
      blink::mojom::AIPageContentIframeContent::NewLocalFrameData(
          std::move(frame_data));

  auto& iframe_node = root_content->root_node->children_nodes.back();
  iframe_node->content_attributes->iframe_data = std::move(iframe_data);

  auto text_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node->content_attributes->dom_node_id = 1;
  text_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 20, 30, 40);
  text_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(11, 21, 31, 41);
  iframe_node->children_nodes.emplace_back(std::move(text_node));

  auto text_node2 =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  text_node2->content_attributes->dom_node_id = 2;
  text_node2->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node2->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(110, 120, 130, 140);
  text_node2->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(111, 121, 131, 141);
  iframe_node->children_nodes.emplace_back(std::move(text_node2));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  std::optional<blink::FrameToken> query_token;
  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        query_token = token;
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token.frame_token) {
          render_frame_info.global_frame_token = main_frame_token;
        } else {
          render_frame_info.global_frame_token = iframe_token;
          render_frame_info.media_data = CreateMediaData();
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token =
            main_frame_token.frame_token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  auto result = ConvertAIPageContentToProto(
      blink::mojom::AIPageContentOptions::New(), main_frame_token,
      page_content_map, get_render_frame_info, frame_token_set, page_content);
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(query_token.has_value());
  EXPECT_EQ(iframe_token.frame_token, *query_token);

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& proto_iframe_node =
      page_content.proto.root_node().children_nodes(0);
  ASSERT_EQ(proto_iframe_node.children_nodes_size(), 2);
  EXPECT_EQ(
      proto_iframe_node.children_nodes(0).content_attributes().attribute_type(),
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  const auto& geometry =
      proto_iframe_node.children_nodes(0).content_attributes().geometry();
  EXPECT_EQ(geometry.outer_bounding_box().x(), 10);
  EXPECT_EQ(geometry.outer_bounding_box().y(), 20);
  EXPECT_EQ(geometry.outer_bounding_box().width(), 30);
  EXPECT_EQ(geometry.outer_bounding_box().height(), 40);
  EXPECT_EQ(geometry.visible_bounding_box().x(), 11);
  EXPECT_EQ(geometry.visible_bounding_box().y(), 21);
  EXPECT_EQ(geometry.visible_bounding_box().width(), 31);
  EXPECT_EQ(geometry.visible_bounding_box().height(), 41);

  EXPECT_EQ(
      proto_iframe_node.children_nodes(1).content_attributes().attribute_type(),
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  // When in non-actionable mode, geometry is only poluated for the
  // accessibility focused node.
  EXPECT_FALSE(
      proto_iframe_node.children_nodes(1).content_attributes().has_geometry());
}

TEST_F(PageContentProtoUtilTest, ConvertPageInteractionInfo) {
  auto root_content = CreatePageContent();
  root_content->page_interaction_info =
      blink::mojom::AIPageContentPageInteractionInfo::New();
  root_content->page_interaction_info->focused_dom_node_id = 1;
  root_content->page_interaction_info->accessibility_focused_dom_node_id = 2;
  root_content->page_interaction_info->mouse_position = gfx::Point(10, 20);

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  const auto& page_interaction_info =
      page_content.proto.page_interaction_info();
  EXPECT_EQ(page_interaction_info.focused_node_id(), 1);
  EXPECT_EQ(page_interaction_info.accessibility_focused_node_id(), 2);
  EXPECT_EQ(page_interaction_info.mouse_position().x(), 10);
  EXPECT_EQ(page_interaction_info.mouse_position().y(), 20);
}

TEST_F(PageContentProtoUtilTest, AccessibilityFocusedFrame_MainFrame) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->frame_data->frame_interaction_info
      ->accessibility_focused_dom_node_id = 123;

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        render_frame_info.global_frame_token = main_frame_token;
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  const auto& page_interaction_info =
      page_content.proto.page_interaction_info();
  ASSERT_TRUE(page_interaction_info.has_accessibility_focused_frame());
  EXPECT_EQ(
      page_interaction_info.accessibility_focused_frame().serialized_token(),
      main_frame_token.frame_token.ToString());
}

TEST_F(PageContentProtoUtilTest, AccessibilityFocusedFrame_Iframe) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  auto iframe_token = CreateFrameToken();
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;
  auto iframe_page_content = CreatePageContent();
  iframe_page_content->frame_data->frame_interaction_info
      ->accessibility_focused_dom_node_id = 123;
  iframe_data->content =
      blink::mojom::AIPageContentIframeContent::NewLocalFrameData(
          std::move(iframe_page_content->frame_data));

  root_content->root_node->children_nodes.back()
      ->content_attributes->iframe_data = std::move(iframe_data);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token.frame_token) {
          render_frame_info.global_frame_token = main_frame_token;
        } else {
          render_frame_info.global_frame_token = iframe_token;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  const auto& page_interaction_info =
      page_content.proto.page_interaction_info();
  ASSERT_TRUE(page_interaction_info.has_accessibility_focused_frame());
  EXPECT_EQ(
      page_interaction_info.accessibility_focused_frame().serialized_token(),
      iframe_token.frame_token.ToString());
}

TEST_F(PageContentProtoUtilTest, AccessibilityFocusedFrame_None) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        render_frame_info.global_frame_token = main_frame_token;
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  const auto& page_interaction_info =
      page_content.proto.page_interaction_info();
  ASSERT_TRUE(page_interaction_info.has_accessibility_focused_frame());
  EXPECT_TRUE(page_interaction_info.accessibility_focused_frame()
                  .serialized_token()
                  .empty());
}

TEST_F(PageContentProtoUtilTest, ConvertMainFrameInteractionInfo) {
  auto root_content = CreatePageContent();

  auto frame_data = MakeFrameDataForTest();
  frame_data->frame_interaction_info->selection =
      blink::mojom::AIPageContentSelection::New();
  frame_data->frame_interaction_info->selection->selected_text =
      "selected text";
  frame_data->frame_interaction_info->selection->start_dom_node_id = 1u;
  frame_data->frame_interaction_info->selection->end_dom_node_id = 2u;
  frame_data->frame_interaction_info->selection->start_offset = 3u;
  frame_data->frame_interaction_info->selection->end_offset = 4u;
  frame_data->frame_interaction_info->focused_dom_node_id = 1;
  frame_data->frame_interaction_info->accessibility_focused_dom_node_id = 2;

  root_content->frame_data = std::move(frame_data);

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  const auto& main_frame_data = page_content.proto.main_frame_data();
  const auto& frame_interaction_info = main_frame_data.frame_interaction_info();
  const auto& selection = frame_interaction_info.selection();
  EXPECT_EQ(selection.selected_text(), "selected text");
  EXPECT_EQ(selection.start_node_id(), 1);
  EXPECT_EQ(selection.end_node_id(), 2);
  EXPECT_EQ(selection.start_offset(), 3);
  EXPECT_EQ(selection.end_offset(), 4);
  EXPECT_EQ(frame_interaction_info.focused_node_id(), 1);
  EXPECT_EQ(frame_interaction_info.accessibility_focused_node_id(), 2);
}

TEST_F(PageContentProtoUtilTest, ConvertAnnotatedRoles) {
  auto root_content = CreatePageContent();
  auto container_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kHeader);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kNav);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kSearch);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kMain);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kArticle);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kSection);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kAside);
  container_node->content_attributes->annotated_roles.push_back(
      blink::mojom::AIPageContentAnnotatedRole::kFooter);
  root_content->root_node->children_nodes.emplace_back(
      std::move(container_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& container_node_attributes_proto =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  EXPECT_EQ(container_node_attributes_proto.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles_size(), 8);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(0),
            optimization_guide::proto::ANNOTATED_ROLE_HEADER);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(1),
            optimization_guide::proto::ANNOTATED_ROLE_NAV);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(2),
            optimization_guide::proto::ANNOTATED_ROLE_SEARCH);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(3),
            optimization_guide::proto::ANNOTATED_ROLE_MAIN);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(4),
            optimization_guide::proto::ANNOTATED_ROLE_ARTICLE);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(5),
            optimization_guide::proto::ANNOTATED_ROLE_SECTION);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(6),
            optimization_guide::proto::ANNOTATED_ROLE_ASIDE);
  EXPECT_EQ(container_node_attributes_proto.annotated_roles(7),
            optimization_guide::proto::ANNOTATED_ROLE_FOOTER);
}

TEST_F(PageContentProtoUtilTest, ConvertDialogAttributeTypes) {
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(CreateContentNode(
      blink::mojom::AIPageContentAttributeType::kDialogModal));
  root_content->root_node->children_nodes.emplace_back(CreateContentNode(
      blink::mojom::AIPageContentAttributeType::kDialogModeless));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODAL);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(1)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODELESS);
}

TEST_F(PageContentProtoUtilTest, ConvertLabelAttributeType) {
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kLabel));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
}

TEST_F(PageContentProtoUtilTest, ConvertMathData) {
  auto root_content = CreatePageContent();
  auto math_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kMath);
  math_node->content_attributes->math_data =
      blink::mojom::AIPageContentMathData::New();
  math_node->content_attributes->math_data->stripped_mathml =
      "<math><mfrac><mi>x</mi><mn>2</mn></mfrac></math>";
  math_node->content_attributes->math_data->is_block = true;
  root_content->root_node->children_nodes.emplace_back(std::move(math_node));

  auto math_node_omitted =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kMath);
  math_node_omitted->content_attributes->math_data =
      blink::mojom::AIPageContentMathData::New();
  math_node_omitted->content_attributes->math_data->is_block = false;
  root_content->root_node->children_nodes.emplace_back(
      std::move(math_node_omitted));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_MATH);
  const auto& math_data = page_content.proto.root_node()
                              .children_nodes(0)
                              .content_attributes()
                              .math_data();
  EXPECT_TRUE(math_data.has_stripped_mathml());
  EXPECT_EQ(math_data.stripped_mathml(),
            "<math><mfrac><mi>x</mi><mn>2</mn></mfrac></math>");
  EXPECT_TRUE(math_data.is_block());

  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(1)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_MATH);
  const auto& math_data_omitted = page_content.proto.root_node()
                                      .children_nodes(1)
                                      .content_attributes()
                                      .math_data();
  EXPECT_FALSE(math_data_omitted.has_stripped_mathml());
  EXPECT_FALSE(math_data_omitted.is_block());
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_MathNode) {
  auto root_content = CreatePageContent();
  auto math_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kMath);
  math_node->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  root_content->root_node->children_nodes.emplace_back(std::move(math_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "text_info present, but node isn't kText"}));
}

TEST_F(PageContentProtoUtilTest, AttributeTypeDoesNotMatchData_MathData) {
  auto root_content = CreatePageContent();
  auto container_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  container_node->content_attributes->math_data =
      blink::mojom::AIPageContentMathData::New();
  root_content->root_node->children_nodes.emplace_back(
      std::move(container_node));

  AIPageContentResult page_content;
  EXPECT_THAT(ConvertAIPageContentToProto(root_content, page_content),
              base::test::ErrorIs(AIPageContentError{
                  AIPageContentExtractionStatus::kAttributeTypeMismatch,
                  "math_data present, but node isn't kMath"}));
}

TEST_F(PageContentProtoUtilTest, ConvertFormData) {
  auto root_content = CreatePageContent();
  auto form_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kForm);
  form_node->content_attributes->form_data =
      blink::mojom::AIPageContentFormData::New();
  form_node->content_attributes->form_data->form_name = "form name";
  root_content->root_node->children_nodes.emplace_back(std::move(form_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& form_data_proto = page_content.proto.root_node()
                                    .children_nodes(0)
                                    .content_attributes()
                                    .form_data();
  EXPECT_EQ(form_data_proto.form_name(), "form name");
}

TEST_F(PageContentProtoUtilTest, ConvertFormControlData) {
  auto root_content = CreatePageContent();
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kSelectOne;
  form_control_node->content_attributes->form_control_data->field_name =
      "field name";
  form_control_node->content_attributes->form_control_data->field_value =
      "field value";
  form_control_node->content_attributes->form_control_data->placeholder =
      "placeholder";
  form_control_node->content_attributes->form_control_data->is_checked = true;
  form_control_node->content_attributes->form_control_data->is_required = false;
  form_control_node->content_attributes->form_control_data->is_readonly = true;
  // Provide interaction info to verify read-only is not mapped to disabled.
  form_control_node->content_attributes->node_interaction_info =
      blink::mojom::AIPageContentNodeInteractionInfo::New();
  form_control_node->content_attributes->node_interaction_info->is_disabled =
      false;
  form_control_node->content_attributes->form_control_data->select_options
      .push_back(blink::mojom::AIPageContentSelectOption::New());
  form_control_node->content_attributes->form_control_data->select_options[0]
      ->value = "option value";
  form_control_node->content_attributes->form_control_data->select_options[0]
      ->text = "option text";
  form_control_node->content_attributes->form_control_data->select_options[0]
      ->is_selected = true;
  form_control_node->content_attributes->form_control_data->select_options[0]
      ->disabled = false;
  form_control_node->content_attributes->form_control_data->select_options
      .push_back(blink::mojom::AIPageContentSelectOption::New());
  form_control_node->content_attributes->form_control_data->select_options[1]
      ->value = "disabled option value";
  form_control_node->content_attributes->form_control_data->select_options[1]
      ->text = "disabled option text";
  form_control_node->content_attributes->form_control_data->select_options[1]
      ->is_selected = false;
  form_control_node->content_attributes->form_control_data->select_options[1]
      ->disabled = true;
  // The canonical redaction signal now lives on ContentAttributes. The proto
  // form-control field is kept only for compatibility.
  form_control_node->content_attributes->redaction_decision =
      blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary;
  root_content->root_node->children_nodes.emplace_back(
      std::move(form_control_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& form_control_data_proto = page_content.proto.root_node()
                                            .children_nodes(0)
                                            .content_attributes()
                                            .form_control_data();
  EXPECT_EQ(form_control_data_proto.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_ONE);
  EXPECT_EQ(form_control_data_proto.field_name(), "field name");
  EXPECT_EQ(form_control_data_proto.field_value(), "field value");
  EXPECT_EQ(form_control_data_proto.placeholder(), "placeholder");
  EXPECT_TRUE(form_control_data_proto.is_checked());
  EXPECT_FALSE(form_control_data_proto.is_required());
  EXPECT_FALSE(page_content.proto.root_node()
                   .children_nodes(0)
                   .content_attributes()
                   .interaction_info()
                   .is_disabled());
  EXPECT_TRUE(form_control_data_proto.is_readonly());
  ASSERT_EQ(form_control_data_proto.select_options_size(), 2);
  EXPECT_EQ(form_control_data_proto.select_options(0).value(), "option value");
  EXPECT_EQ(form_control_data_proto.select_options(0).text(), "option text");
  EXPECT_TRUE(form_control_data_proto.select_options(0).is_selected());
  EXPECT_TRUE(form_control_data_proto.select_options(0).has_is_disabled());
  EXPECT_FALSE(form_control_data_proto.select_options(0).is_disabled());
  EXPECT_EQ(form_control_data_proto.select_options(1).value(),
            "disabled option value");
  EXPECT_EQ(form_control_data_proto.select_options(1).text(),
            "disabled option text");
  EXPECT_FALSE(form_control_data_proto.select_options(1).is_selected());
  EXPECT_TRUE(form_control_data_proto.select_options(1).has_is_disabled());
  EXPECT_TRUE(form_control_data_proto.select_options(1).is_disabled());
  EXPECT_EQ(
      page_content.proto.root_node()
          .children_nodes(0)
          .content_attributes()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  EXPECT_EQ(
      form_control_data_proto.redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  EXPECT_TRUE(form_control_data_proto.has_has_datalist());
  EXPECT_FALSE(form_control_data_proto.has_datalist());
  EXPECT_FALSE(form_control_data_proto.has_aria_autocomplete());
}

TEST_F(PageContentProtoUtilTest, ConvertFormControlAutocompleteSignals) {
  struct TestCase {
    bool has_datalist;
    std::optional<blink::mojom::AIPageContentAriaAutocomplete>
        mojom_aria_autocomplete;
    bool expected_has_aria_autocomplete;
    optimization_guide::proto::AriaAutocomplete
        expected_proto_aria_autocomplete;
  };
  static constexpr TestCase kTestCases[] = {
      {true, std::nullopt, false,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {false, blink::mojom::AIPageContentAriaAutocomplete::kNone, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_NONE},
      {false, blink::mojom::AIPageContentAriaAutocomplete::kInline, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_INLINE},
      {true, blink::mojom::AIPageContentAriaAutocomplete::kList, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_LIST},
      {false, blink::mojom::AIPageContentAriaAutocomplete::kBoth, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_BOTH},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "has_datalist=" << test_case.has_datalist
                 << " expected_aria_autocomplete="
                 << test_case.expected_proto_aria_autocomplete);
    auto root_content = CreatePageContent();
    auto form_control_node = CreateContentNode(
        blink::mojom::AIPageContentAttributeType::kFormControl);
    form_control_node->content_attributes->form_control_data =
        blink::mojom::AIPageContentFormControlData::New();
    form_control_node->content_attributes->form_control_data
        ->form_control_type = blink::mojom::FormControlType::kInputText;
    form_control_node->content_attributes->form_control_data->has_datalist =
        test_case.has_datalist;
    form_control_node->content_attributes->form_control_data
        ->aria_autocomplete = test_case.mojom_aria_autocomplete;
    form_control_node->content_attributes->redaction_decision =
        blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary;
    root_content->root_node->children_nodes.emplace_back(
        std::move(form_control_node));

    AIPageContentResult page_content;
    EXPECT_TRUE(
        ConvertAIPageContentToProto(root_content, page_content).has_value());
    ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
    const auto& form_control_data_proto = page_content.proto.root_node()
                                              .children_nodes(0)
                                              .content_attributes()
                                              .form_control_data();
    EXPECT_TRUE(form_control_data_proto.has_has_datalist());
    EXPECT_EQ(form_control_data_proto.has_datalist(), test_case.has_datalist);
    EXPECT_EQ(form_control_data_proto.has_aria_autocomplete(),
              test_case.expected_has_aria_autocomplete);
    EXPECT_EQ(form_control_data_proto.aria_autocomplete(),
              test_case.expected_proto_aria_autocomplete);
  }
}

TEST_F(PageContentProtoUtilTest, ConvertRangeGroupFormControlData) {
  auto root_content = CreatePageContent();
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kRangeGroup;
  root_content->root_node->children_nodes.emplace_back(
      std::move(form_control_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(page_content.proto.root_node()
                .children_nodes(0)
                .content_attributes()
                .form_control_data()
                .form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_UNSPECIFIED);
}

TEST_F(PageContentProtoUtilTest, ConvertInteractionDisabledReasons) {
  auto root_content = CreatePageContent();
  auto container_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  container_node->content_attributes->node_interaction_info =
      blink::mojom::AIPageContentNodeInteractionInfo::New();
  // These reasons are not legacy is_disabled signals, but consumers still need
  // the exact APC reason in the proto.
  auto& disabled_reasons =
      container_node->content_attributes->node_interaction_info
          ->interaction_disabled_reasons;
  disabled_reasons.push_back(
      blink::mojom::AIPageContentInteractionDisabledReason::kAriaHidden);
  disabled_reasons.push_back(
      blink::mojom::AIPageContentInteractionDisabledReason::
          kAriaRolePresentational);
  disabled_reasons.push_back(
      blink::mojom::AIPageContentInteractionDisabledReason::kPointerEventsNone);
  disabled_reasons.push_back(
      blink::mojom::AIPageContentInteractionDisabledReason::
          kVisuallyUnreachable);
  root_content->root_node->children_nodes.emplace_back(
      std::move(container_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& interaction_info = page_content.proto.root_node()
                                     .children_nodes(0)
                                     .content_attributes()
                                     .interaction_info();
  EXPECT_FALSE(interaction_info.is_disabled());
  EXPECT_THAT(
      interaction_info.interaction_disabled_reasons(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_HIDDEN,
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_ARIA_ROLE_PRESENTATIONAL,
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE,
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE));
}

TEST_F(PageContentProtoUtilTest, ConvertClickabilityReasonsMouseEnterAndOver) {
  auto root_content = CreatePageContent();
  auto container_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  container_node->content_attributes->node_interaction_info =
      blink::mojom::AIPageContentNodeInteractionInfo::New();
  auto& clickability_reasons =
      container_node->content_attributes->node_interaction_info
          ->clickability_reasons;
  clickability_reasons.push_back(
      blink::mojom::AIPageContentClickabilityReason::kMouseEnter);
  clickability_reasons.push_back(
      blink::mojom::AIPageContentClickabilityReason::kMouseOver);
  root_content->root_node->children_nodes.emplace_back(
      std::move(container_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& interaction_info = page_content.proto.root_node()
                                     .children_nodes(0)
                                     .content_attributes()
                                     .interaction_info();
  EXPECT_THAT(interaction_info.clickability_reasons(),
              testing::UnorderedElementsAre(
                  optimization_guide::proto::CLICKABILITY_REASON_MOUSE_ENTER,
                  optimization_guide::proto::CLICKABILITY_REASON_MOUSE_OVER));
}

TEST_F(PageContentProtoUtilTest, ConvertNodeInteractionInfoOmitsFalseBooleans) {
  auto root_content = CreatePageContent();

  auto false_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  false_node->content_attributes->node_interaction_info =
      blink::mojom::AIPageContentNodeInteractionInfo::New();
  false_node->content_attributes->node_interaction_info->is_focusable = false;
  false_node->content_attributes->node_interaction_info->is_tabbable = false;
  false_node->content_attributes->node_interaction_info
      ->has_aria_activedescendant = false;
  false_node->content_attributes->node_interaction_info->is_disabled = false;
  root_content->root_node->children_nodes.emplace_back(std::move(false_node));

  auto true_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  true_node->content_attributes->node_interaction_info =
      blink::mojom::AIPageContentNodeInteractionInfo::New();
  true_node->content_attributes->node_interaction_info->is_focusable = true;
  true_node->content_attributes->node_interaction_info->is_tabbable = true;
  true_node->content_attributes->node_interaction_info
      ->has_aria_activedescendant = true;
  true_node->content_attributes->node_interaction_info->is_disabled = true;
  root_content->root_node->children_nodes.emplace_back(std::move(true_node));

  AIPageContentResult page_content;
  ASSERT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 2);

  const auto& false_attrs =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  ASSERT_TRUE(false_attrs.has_interaction_info());
  const auto& false_info = false_attrs.interaction_info();
  EXPECT_FALSE(false_info.has_is_focusable());
  EXPECT_FALSE(false_info.is_focusable());
  EXPECT_FALSE(false_info.has_is_tabbable());
  EXPECT_FALSE(false_info.is_tabbable());
  EXPECT_FALSE(false_info.has_has_aria_activedescendant());
  EXPECT_FALSE(false_info.has_aria_activedescendant());
  EXPECT_FALSE(false_info.has_is_disabled());
  EXPECT_FALSE(false_info.is_disabled());

  const auto& true_attrs =
      page_content.proto.root_node().children_nodes(1).content_attributes();
  ASSERT_TRUE(true_attrs.has_interaction_info());
  const auto& true_info = true_attrs.interaction_info();
  EXPECT_TRUE(true_info.has_is_focusable());
  EXPECT_TRUE(true_info.is_focusable());
  EXPECT_TRUE(true_info.has_is_tabbable());
  EXPECT_TRUE(true_info.is_tabbable());
  EXPECT_TRUE(true_info.has_has_aria_activedescendant());
  EXPECT_TRUE(true_info.has_aria_activedescendant());
  EXPECT_TRUE(true_info.has_is_disabled());
  EXPECT_TRUE(true_info.is_disabled());
}

TEST_F(PageContentProtoUtilTest, OmitsDefaultFieldValues) {
  auto root_content = CreatePageContent();

  // Text node with all default/empty values.
  auto default_text =
      CreateTextNode("hi", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0));
  default_text->content_attributes->label = "";
  default_text->content_attributes->is_ad_related = false;
  default_text->content_attributes->redaction_decision =
      blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary;
  default_text->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  default_text->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(0, 0, 0, 0);
  default_text->content_attributes->geometry->fragment_visible_bounding_boxes
      .emplace_back(0, 0, 0, 0);
  default_text->content_attributes->geometry->css_position =
      blink::mojom::AIPageContentCssPosition::kStatic;
  root_content->root_node->children_nodes.emplace_back(std::move(default_text));

  // Form control keeps `redaction_decision` explicit.
  auto default_fc =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  default_fc->content_attributes->redaction_decision =
      blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary;
  root_content->root_node->children_nodes.emplace_back(std::move(default_fc));

  // Non-default text node keeps explicit fields.
  auto non_default_text =
      CreateTextNode("yo", blink::mojom::AIPageContentTextSize::kL,
                     /*has_emphasis=*/true, MakeRgbColor(1, 2, 3));
  non_default_text->content_attributes->label = "greeting";
  non_default_text->content_attributes->is_ad_related = true;
  non_default_text->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  non_default_text->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(0, 0, 3, 4);
  non_default_text->content_attributes->geometry->css_position =
      blink::mojom::AIPageContentCssPosition::kFixed;
  root_content->root_node->children_nodes.emplace_back(
      std::move(non_default_text));

  AIPageContentResult page_content;
  ASSERT_TRUE(ConvertAIPageContentToProto(
                  root_content, page_content, /*main_frame_url=*/std::nullopt,
                  /*main_frame_token_override=*/std::nullopt,
                  blink::mojom::AIPageContentMode::kActionableElements)
                  .has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 3);

  const auto& attrs0 =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  EXPECT_FALSE(attrs0.has_label());
  EXPECT_FALSE(attrs0.has_is_ad_related());
  EXPECT_FALSE(attrs0.has_redaction_decision());
  EXPECT_FALSE(attrs0.text_data().text_style().has_text_size());
  EXPECT_EQ(attrs0.text_data().text_style().text_size(),
            optimization_guide::proto::TEXT_SIZE_M_DEFAULT);
  EXPECT_FALSE(attrs0.text_data().text_style().has_has_emphasis());
  ASSERT_TRUE(attrs0.has_geometry());
  EXPECT_FALSE(attrs0.geometry().has_css_position());
  EXPECT_EQ(attrs0.geometry().css_position(),
            optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT);
  EXPECT_FALSE(attrs0.geometry().has_outer_bounding_box());
  EXPECT_FALSE(attrs0.geometry().has_visible_bounding_box());
  EXPECT_TRUE(attrs0.geometry().fragment_visible_bounding_boxes().empty());

  const auto& attrs1 =
      page_content.proto.root_node().children_nodes(1).content_attributes();
  EXPECT_TRUE(attrs1.has_redaction_decision());

  const auto& attrs2 =
      page_content.proto.root_node().children_nodes(2).content_attributes();
  EXPECT_TRUE(attrs2.has_label());
  EXPECT_EQ(attrs2.label(), "greeting");
  EXPECT_TRUE(attrs2.has_is_ad_related());
  EXPECT_TRUE(attrs2.text_data().text_style().has_text_size());
  EXPECT_TRUE(attrs2.text_data().text_style().has_has_emphasis());
  EXPECT_TRUE(attrs2.has_geometry());
  EXPECT_TRUE(attrs2.geometry().has_css_position());
  EXPECT_TRUE(attrs2.geometry().has_outer_bounding_box());
  EXPECT_FALSE(attrs2.geometry().has_visible_bounding_box());
  EXPECT_TRUE(attrs2.geometry().outer_bounding_box().has_x());
  EXPECT_TRUE(attrs2.geometry().outer_bounding_box().has_y());
  EXPECT_TRUE(attrs2.geometry().outer_bounding_box().has_width());
  EXPECT_TRUE(attrs2.geometry().outer_bounding_box().has_height());
}

TEST_F(PageContentProtoUtilTest, ConvertFormControlDataRedactionDecision) {
  auto root_content = CreatePageContent();

  // Test kUnredacted_EmptyPassword
  auto empty_password_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  empty_password_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  empty_password_node->content_attributes->form_control_data
      ->form_control_type = blink::mojom::FormControlType::kInputPassword;
  empty_password_node->content_attributes->form_control_data->field_name =
      "empty_password_field";
  empty_password_node->content_attributes->form_control_data->field_value = "";
  empty_password_node->content_attributes->redaction_decision =
      blink::mojom::AIPageContentRedactionDecision::kUnredacted_EmptyPassword;
  root_content->root_node->children_nodes.emplace_back(
      std::move(empty_password_node));

  // Test kRedacted_HasBeenPassword
  auto redacted_password_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  redacted_password_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  redacted_password_node->content_attributes->form_control_data
      ->form_control_type = blink::mojom::FormControlType::kInputPassword;
  redacted_password_node->content_attributes->form_control_data->field_name =
      "redacted_password_field";
  // field_value is not set when redacted
  redacted_password_node->content_attributes->redaction_decision =
      blink::mojom::AIPageContentRedactionDecision::kRedacted_HasBeenPassword;
  root_content->root_node->children_nodes.emplace_back(
      std::move(redacted_password_node));

  // Test kUnredacted_EmptyCustomPassword
  auto custom_password_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  custom_password_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  custom_password_node->content_attributes->form_control_data
      ->form_control_type = blink::mojom::FormControlType::kInputText;
  custom_password_node->content_attributes->form_control_data->field_name =
      "custom_password_field";
  custom_password_node->content_attributes->form_control_data->field_value = "";
  custom_password_node->content_attributes->redaction_decision = blink::mojom::
      AIPageContentRedactionDecision::kUnredacted_EmptyCustomPassword;
  root_content->root_node->children_nodes.emplace_back(
      std::move(custom_password_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 3);

  // Test first node: kUnredacted_EmptyPassword
  const auto& empty_password_proto = page_content.proto.root_node()
                                         .children_nodes(0)
                                         .content_attributes()
                                         .form_control_data();
  EXPECT_EQ(empty_password_proto.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD);
  EXPECT_EQ(empty_password_proto.field_name(), "empty_password_field");
  EXPECT_EQ(empty_password_proto.field_value(), "");  // Empty password
  EXPECT_EQ(
      empty_password_proto.redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);

  // Test second node: kRedacted_HasBeenPassword
  const auto& redacted_password_proto = page_content.proto.root_node()
                                            .children_nodes(1)
                                            .content_attributes()
                                            .form_control_data();
  EXPECT_EQ(redacted_password_proto.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD);
  EXPECT_EQ(redacted_password_proto.field_name(), "redacted_password_field");
  EXPECT_EQ(redacted_password_proto.field_value(), "");  // Empty when redacted
  EXPECT_EQ(
      redacted_password_proto.redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  EXPECT_EQ(
      page_content.proto.root_node()
          .children_nodes(0)
          .content_attributes()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);
  EXPECT_EQ(
      page_content.proto.root_node()
          .children_nodes(1)
          .content_attributes()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  // Test third node: kUnredacted_EmptyCustomPassword
  const auto& custom_password_proto = page_content.proto.root_node()
                                          .children_nodes(2)
                                          .content_attributes()
                                          .form_control_data();
  EXPECT_EQ(custom_password_proto.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  EXPECT_EQ(custom_password_proto.field_name(), "custom_password_field");
  EXPECT_EQ(custom_password_proto.field_value(), "");
  EXPECT_EQ(
      custom_password_proto.redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);
  EXPECT_EQ(
      page_content.proto.root_node()
          .children_nodes(2)
          .content_attributes()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);
}

TEST_F(PageContentProtoUtilTest, ConvertContentAttributesRedactionDecision) {
  auto root_content = CreatePageContent();
  auto anchor_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kAnchor);
  anchor_node->content_attributes->redaction_decision = blink::mojom::
      AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS;
  root_content->root_node->children_nodes.emplace_back(std::move(anchor_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  EXPECT_EQ(
      page_content.proto.root_node()
          .children_nodes(0)
          .content_attributes()
          .redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
}

TEST_F(PageContentProtoUtilTest, ConvertLabel) {
  auto root_content = CreatePageContent();
  auto anchor_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kAnchor);
  anchor_node->content_attributes->label = "aria label";
  root_content->root_node->children_nodes.emplace_back(std::move(anchor_node));

  AIPageContentResult page_content;
  EXPECT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& anchor_attributes =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  EXPECT_EQ(anchor_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  EXPECT_EQ(anchor_attributes.label(), "aria label");
}

TEST_F(PageContentProtoUtilTestWithWebContents, ConvertPopup) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);
  auto mojom_content = CreatePageContent();

  blink::mojom::AIPageContentPopupPtr popup =
      blink::mojom::AIPageContentPopup::New();
  popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  popup->root_node->children_nodes.push_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText));
  popup->root_node->children_nodes.push_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText));
  popup->opener_dom_node_id = 1;
  popup->visible_bounding_box = gfx::Rect(0, 0, 200, 200);
  mojom_content->frame_data->popup = std::move(popup);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(mojom_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token_.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.serialized_server_token = token.ToString();
          // MOCK: signal that the browser process verified this popup.
          render_frame_info.has_active_popup = true;
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
          return render_frame_info;
        }
        return std::nullopt;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;

  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  EXPECT_EQ(page_content.proto.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(page_content.proto.root_node().children_nodes_size(), 0);

  ASSERT_TRUE(page_content.proto.has_popup_window());
  EXPECT_EQ(
      page_content.proto.popup_window().root_node().children_nodes().size(), 2);
  EXPECT_EQ(
      page_content.proto.popup_window().opener_common_ancestor_dom_node_id(),
      1);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      0,  // kValid
      1);
}

TEST_F(PageContentProtoUtilTestWithWebContents,
       ConvertPopupBoundsWithinToleranceKept) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);
  auto mojom_content = CreatePageContent();

  blink::mojom::AIPageContentPopupPtr popup =
      blink::mojom::AIPageContentPopup::New();
  popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);

  auto node = CreateTextNode("label", blink::mojom::AIPageContentTextSize::kM,
                             false, 0);
  node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  popup->root_node->children_nodes.push_back(std::move(node));

  popup->opener_dom_node_id = 1;
  // Renderer claims (0, 0, 202, 200) (2px deviation, <= 3px tolerance)
  popup->visible_bounding_box = gfx::Rect(0, 0, 202, 200);
  mojom_content->frame_data->popup = std::move(popup);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(mojom_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token_.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.serialized_server_token = token.ToString();
          render_frame_info.has_active_popup = true;
          // Browser asserts (0, 0, 200, 200)
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
          return render_frame_info;
        }
        return std::nullopt;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;

  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  ASSERT_TRUE(page_content.proto.has_popup_window());

  // Within tolerance:
  // 1. The browser-validated bounds are reported!
  const auto& popup_box =
      page_content.proto.popup_window().visible_bounding_box();
  EXPECT_EQ(popup_box.x(), 0);
  EXPECT_EQ(popup_box.y(), 0);
  EXPECT_EQ(popup_box.width(), 200);
  EXPECT_EQ(popup_box.height(), 200);

  // 2. And all nodes are kept intact!
  const auto& popup_root = page_content.proto.popup_window().root_node();
  ASSERT_EQ(popup_root.children_nodes().size(), 1);
  EXPECT_EQ(popup_root.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "label");

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      0,  // kValid
      1);
}

TEST_F(PageContentProtoUtilTestWithWebContents,
       ConvertPopupMismatchedBoundsStripsAllNodes) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);
  auto mojom_content = CreatePageContent();

  blink::mojom::AIPageContentPopupPtr popup =
      blink::mojom::AIPageContentPopup::New();
  popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);

  // Text node inside the popup
  auto node = CreateTextNode("inside", blink::mojom::AIPageContentTextSize::kM,
                             false, 0);
  node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  popup->root_node->children_nodes.push_back(std::move(node));

  popup->opener_dom_node_id = 1;
  // Renderer claims the popup spans (0, 0, 205, 200) (5px deviation on width, >
  // 3px tolerance)
  popup->visible_bounding_box = gfx::Rect(0, 0, 205, 200);
  mojom_content->frame_data->popup = std::move(popup);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(mojom_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token_.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.serialized_server_token = token.ToString();
          render_frame_info.has_active_popup = true;
          // Browser-validated bounds are (0, 0, 200, 200)
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
          return render_frame_info;
        }
        return std::nullopt;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;

  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  ASSERT_TRUE(page_content.proto.has_popup_window());

  // Since the deviation (5px) is greater than our 3px tolerance:
  // 1. The trusted bounds are still reported!
  const auto& popup_box =
      page_content.proto.popup_window().visible_bounding_box();
  EXPECT_EQ(popup_box.x(), 0);
  EXPECT_EQ(popup_box.y(), 0);
  EXPECT_EQ(popup_box.width(), 200);
  EXPECT_EQ(popup_box.height(), 200);

  // 2. But all children nodes have been completely stripped!
  const auto& popup_root = page_content.proto.popup_window().root_node();
  EXPECT_EQ(popup_root.children_nodes().size(), 0);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      4,  // kMismatchedBounds
      1);
}

TEST_F(PageContentProtoUtilTestWithWebContents,
       ConvertPopupVerifyBoundsEmptyBoundsSkips) {
  auto mojom_content = CreatePageContent();

  blink::mojom::AIPageContentPopupPtr popup =
      blink::mojom::AIPageContentPopup::New();
  popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);

  auto text_node =
      CreateTextNode("text", blink::mojom::AIPageContentTextSize::kM, false, 0);
  text_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  text_node->content_attributes->geometry->outer_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  text_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 10, 50, 50);
  popup->root_node->children_nodes.push_back(std::move(text_node));
  popup->opener_dom_node_id = 1;
  popup->visible_bounding_box = gfx::Rect(0, 0, 200, 200);
  mojom_content->frame_data->popup = std::move(popup);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(mojom_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token_.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.serialized_server_token = token.ToString();
          render_frame_info.has_active_popup = true;
          render_frame_info.popup_bounds_in_dips = gfx::Rect();
          return render_frame_info;
        }
        return std::nullopt;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;

  auto options = blink::mojom::AIPageContentOptions::New();
  options->mode = blink::mojom::AIPageContentMode::kActionableElements;

  EXPECT_TRUE(ConvertAIPageContentToProto(
                  std::move(options), main_frame_token_, page_content_map,
                  get_render_frame_info, frame_token_set, page_content)
                  .has_value());

  EXPECT_FALSE(page_content.proto.has_popup_window());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      3,  // kEmptyBounds
      1);
}

TEST_F(PageContentProtoUtilTest, ConvertPopupNotAuthorized) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);
  auto main_frame_token = CreateFrameToken();
  auto mojom_content = CreatePageContent();

  blink::mojom::AIPageContentPopupPtr popup =
      blink::mojom::AIPageContentPopup::New();
  popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  popup->opener_dom_node_id = 1;
  mojom_content->frame_data->popup = std::move(popup);

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(mojom_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token;
          render_frame_info.serialized_server_token = token.ToString();
          // MOCK: Signal that browser process DID NOT find an active popup.
          render_frame_info.has_active_popup = false;
          return render_frame_info;
        }
        return std::nullopt;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;

  // Should succeed but with NO popup data because the frame is not authorized.
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  EXPECT_FALSE(page_content.proto.has_popup_window());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      2,  // kNoActivePopup
      1);
}

TEST_F(PageContentProtoUtilTestWithWebContents, ConvertPopupPriority) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);

  auto root_content = CreatePageContent();

  // Main frame popup
  blink::mojom::AIPageContentPopupPtr main_popup =
      blink::mojom::AIPageContentPopup::New();
  main_popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  main_popup->root_node->children_nodes.push_back(CreateTextNode(
      "main popup text", blink::mojom::AIPageContentTextSize::kM, false, 0));
  main_popup->opener_dom_node_id = 1;
  main_popup->visible_bounding_box = gfx::Rect(0, 0, 200, 200);
  root_content->frame_data->popup = std::move(main_popup);

  // Add an iframe
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("child");
  auto iframe_token = child_rfh->GetGlobalFrameToken();
  auto iframe_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe);
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;

  auto iframe_frame_data = blink::mojom::AIPageContentFrameData::New();
  iframe_frame_data->frame_interaction_info =
      blink::mojom::AIPageContentFrameInteractionInfo::New();
  // Iframe popup
  blink::mojom::AIPageContentPopupPtr iframe_popup =
      blink::mojom::AIPageContentPopup::New();
  iframe_popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  iframe_popup->root_node->children_nodes.push_back(CreateTextNode(
      "iframe popup text", blink::mojom::AIPageContentTextSize::kM, false, 0));
  iframe_popup->opener_dom_node_id = 100;
  iframe_popup->visible_bounding_box = gfx::Rect(0, 0, 200, 200);
  iframe_frame_data->popup = std::move(iframe_popup);

  iframe_data->content =
      blink::mojom::AIPageContentIframeContent::NewLocalFrameData(
          std::move(iframe_frame_data));

  iframe_node->content_attributes->iframe_data = std::move(iframe_data);
  root_content->root_node->children_nodes.push_back(std::move(iframe_node));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token_.frame_token) {
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.has_active_popup = true;
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
        } else if (token == iframe_token.frame_token) {
          render_frame_info.global_frame_token = iframe_token;
          render_frame_info.has_active_popup = true;
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
        } else {
          return std::nullopt;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  base::HistogramTester histogram_tester;
  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  // Verify only main frame's popup is present.
  ASSERT_TRUE(page_content.proto.has_popup_window());
  const auto& popup_window = page_content.proto.popup_window();
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(), 1);
  EXPECT_EQ(popup_window.root_node().children_nodes_size(), 1);
  EXPECT_EQ(popup_window.root_node()
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "main popup text");

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      0,  // kValid
      1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus",
      1,  // kAlreadyHasPopup
      1);
}

TEST_F(PageContentProtoUtilTestWithWebContents, ConvertPopupIframeOnly) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentIncludePopupWindows);

  auto root_content = CreatePageContent();
  // No main frame popup.

  // Add an iframe
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("child");
  auto iframe_token = child_rfh->GetGlobalFrameToken();

  auto iframe_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe);
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = iframe_token.frame_token;

  auto iframe_frame_data = blink::mojom::AIPageContentFrameData::New();
  iframe_frame_data->frame_interaction_info =
      blink::mojom::AIPageContentFrameInteractionInfo::New();
  // Iframe popup
  blink::mojom::AIPageContentPopupPtr iframe_popup =
      blink::mojom::AIPageContentPopup::New();
  iframe_popup->root_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kRoot);
  iframe_popup->root_node->children_nodes.push_back(CreateTextNode(
      "iframe popup text", blink::mojom::AIPageContentTextSize::kM, false, 0));
  iframe_popup->opener_dom_node_id = 100;
  iframe_popup->visible_bounding_box = gfx::Rect(0, 0, 200, 200);
  iframe_frame_data->popup = std::move(iframe_popup);

  iframe_data->content =
      blink::mojom::AIPageContentIframeContent::NewLocalFrameData(
          std::move(iframe_frame_data));

  iframe_node->content_attributes->iframe_data = std::move(iframe_data);
  root_content->root_node->children_nodes.push_back(std::move(iframe_node));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(root_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token_.frame_token) {
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.has_active_popup = false;
        } else if (token == iframe_token.frame_token) {
          render_frame_info.global_frame_token = iframe_token;
          render_frame_info.has_active_popup = true;
          render_frame_info.popup_bounds_in_dips = gfx::Rect(0, 0, 200, 200);
        } else {
          return std::nullopt;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  // Verify iframe's popup is present since main frame didn't have one.
  ASSERT_TRUE(page_content.proto.has_popup_window());
  const auto& popup_window = page_content.proto.popup_window();
  EXPECT_EQ(popup_window.opener_common_ancestor_dom_node_id(), 100);
  EXPECT_EQ(popup_window.root_node().children_nodes_size(), 1);
  EXPECT_EQ(popup_window.root_node()
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "iframe popup text");
}

// Test helper to set the geometry of a ContentNode.
void SetGeometry(ContentNode* node, const gfx::Rect& rect) {
  auto* geometry = node->mutable_content_attributes()->mutable_geometry();
  auto* bbox = geometry->mutable_visible_bounding_box();
  bbox->set_x(rect.x());
  bbox->set_y(rect.y());
  bbox->set_width(rect.width());
  bbox->set_height(rect.height());
}

// Test helper to set the z-order of a ContentNode.
void SetZOrder(ContentNode* node, int z_order) {
  node->mutable_content_attributes()
      ->mutable_interaction_info()
      ->set_document_scoped_z_order(z_order);
}

// Test helper to mark a node as an iframe and set its document identifier.
void SetIframeData(ContentNode* node, const DocumentIdentifier& iframe_doc_id) {
  auto* iframe_data = node->mutable_content_attributes()->mutable_iframe_data();
  *(iframe_data->mutable_frame_data()->mutable_document_identifier()) =
      iframe_doc_id;
}

// Test helper to set the node ID of a ContentNode.
void SetNodeID(ContentNode* node, int node_id) {
  node->mutable_content_attributes()->set_common_ancestor_dom_node_id(node_id);
}

TEST(FindNodeAtPointTest, NoTargetFound) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root_node = page_content.mutable_root_node();
  SetGeometry(root_node, gfx::Rect(0, 0, 100, 100));
  SetZOrder(root_node, 0);

  ContentNode* child1 = root_node->add_children_nodes();
  SetGeometry(child1, gfx::Rect(10, 10, 20, 20));
  SetZOrder(child1, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(500, 500));
  EXPECT_EQ(result, std::nullopt);
}

TEST(FindNodeAtPointTest, TargetInMainDocumentBasic) {
  AnnotatedPageContent page_content;
  const std::string main_doc_token = "main_doc";
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(main_doc_token);

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 500, 500));
  SetZOrder(root, 0);

  ContentNode* target_child = root->add_children_nodes();
  SetGeometry(target_child, gfx::Rect(50, 50, 100, 100));
  SetZOrder(target_child, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(75, 75));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(), main_doc_token);
  EXPECT_EQ(result->node, target_child);
}

TEST(FindNodeAtPointTest, TargetInMainDocumentZOrder) {
  AnnotatedPageContent page_content;
  const std::string main_doc_token = "main_doc";
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(main_doc_token);

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 500, 500));
  SetZOrder(root, 0);

  ContentNode* child_low_z = root->add_children_nodes();
  SetGeometry(child_low_z, gfx::Rect(50, 50, 100, 100));
  SetZOrder(child_low_z, 1);

  ContentNode* child_high_z = root->add_children_nodes();
  SetGeometry(child_high_z, gfx::Rect(60, 60, 100, 100));
  // Higher Z-order
  SetZOrder(child_high_z, 2);

  // Hits both child_low_z and child_high_z
  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(70, 70));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(), main_doc_token);
  EXPECT_EQ(result->node, child_high_z);
}

TEST(FindNodeAtPointTest, TargetInsideIframe) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 1000, 1000));
  SetZOrder(root, 0);

  // Setup the iframe node in the main document.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetGeometry(iframe_node_in_main_doc, gfx::Rect(50, 50, 500, 500));
  SetZOrder(iframe_node_in_main_doc, 1);

  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Setup the content *inside* the iframe. Coordinates are absolute. Z-order is
  // document scoped.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();
  SetGeometry(iframe_internal_root, gfx::Rect(50, 50, 500, 500));
  SetZOrder(iframe_internal_root, 0);

  ContentNode* target_node_in_iframe =
      iframe_internal_root->add_children_nodes();
  SetGeometry(target_node_in_iframe, gfx::Rect(100, 100, 50, 50));
  SetZOrder(target_node_in_iframe, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(120, 120));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(),
            iframe_internal_token);
  EXPECT_EQ(result->node, target_node_in_iframe);
}

TEST(FindNodeAtPointTest, TargetInsideIframeLowerZthanParentOverlap) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 1000, 1000));
  SetZOrder(root, 0);

  // Set up main frame node that overlaps the iframe, has a lower z-order than
  // iframe itself but higher than the target node inside iframe.
  ContentNode* main_frame_node = root->add_children_nodes();
  SetGeometry(main_frame_node, gfx::Rect(50, 50, 500, 500));
  SetZOrder(main_frame_node, 2);

  // Setup the iframe node in the main document.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetGeometry(iframe_node_in_main_doc, gfx::Rect(50, 50, 500, 500));
  SetZOrder(iframe_node_in_main_doc, 3);

  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Setup the content *inside* the iframe. Coordinates are absolute. Z-order is
  // document scoped.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();
  SetGeometry(iframe_internal_root, gfx::Rect(50, 50, 500, 500));
  SetZOrder(iframe_internal_root, 0);

  ContentNode* target_node_in_iframe =
      iframe_internal_root->add_children_nodes();
  SetGeometry(target_node_in_iframe, gfx::Rect(50, 50, 500, 500));
  SetZOrder(target_node_in_iframe, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(120, 120));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(),
            iframe_internal_token);
  EXPECT_EQ(result->node, target_node_in_iframe);
}

TEST(FindNodeAtPointTest, IframeHigherZThanOtherNode) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 1000, 1000));
  SetZOrder(root, 0);

  // A regular node in the main document.
  ContentNode* main_doc_node = root->add_children_nodes();
  SetGeometry(main_doc_node, gfx::Rect(100, 100, 200, 200));
  SetZOrder(main_doc_node, 1);

  // An iframe node that also covers the coordinate, but has a higher Z-order.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetGeometry(iframe_node_in_main_doc, gfx::Rect(100, 100, 200, 200));
  SetZOrder(iframe_node_in_main_doc, 2);

  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Content inside the iframe for the recursive call to find a target.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();
  SetGeometry(iframe_internal_root, gfx::Rect(100, 100, 200, 200));
  SetZOrder(iframe_internal_root, 0);

  ContentNode* target_node_in_iframe =
      iframe_internal_root->add_children_nodes();
  SetGeometry(target_node_in_iframe, gfx::Rect(150, 150, 50, 50));
  SetZOrder(target_node_in_iframe, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(160, 160));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(),
            iframe_internal_token);
  EXPECT_EQ(result->node, target_node_in_iframe);
}

TEST(FindNodeAtPointTest, TargetMatchesIframeNodeButNotIframeContents) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetGeometry(root, gfx::Rect(0, 0, 1000, 1000));
  SetZOrder(root, 0);

  // Setup the iframe node in the main document.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetGeometry(iframe_node_in_main_doc, gfx::Rect(50, 50, 500, 500));
  SetZOrder(iframe_node_in_main_doc, 1);

  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Setup the content *inside* the iframe. Coordinates are absolute. Z-order is
  // document scoped.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();
  // Note here the iframe's document does not span the entire iframe node bounds
  // in main frame. This is possible when iframe node has border and padding in
  // main frame.
  SetGeometry(iframe_internal_root, gfx::Rect(100, 100, 400, 400));
  SetZOrder(iframe_internal_root, 0);

  ContentNode* child_node_in_iframe =
      iframe_internal_root->add_children_nodes();
  SetGeometry(child_node_in_iframe, gfx::Rect(100, 100, 400, 400));
  SetZOrder(child_node_in_iframe, 1);

  std::optional<TargetNodeInfo> result =
      FindNodeAtPoint(page_content, gfx::Point(60, 60));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(), "main_doc");
  EXPECT_EQ(result->node, iframe_node_in_main_doc);
}

TEST(FindNodeWithIDTest, NodeNotFound) {
  AnnotatedPageContent page_content;
  std::string main_doc_token = "main_doc";
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(main_doc_token);

  ContentNode* root_node = page_content.mutable_root_node();
  SetNodeID(root_node, 1);

  ContentNode* child1 = root_node->add_children_nodes();
  SetNodeID(child1, 2);

  // Node ID that doesn't exist.
  const int target_node_id = 999;

  std::optional<TargetNodeInfo> result =
      FindNodeWithID(page_content, main_doc_token, target_node_id);
  EXPECT_EQ(result, std::nullopt);
}

TEST(FindNodeWithIDTest, TargetInMainDocument) {
  AnnotatedPageContent page_content;
  const std::string main_doc_token = "main_doc";
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(main_doc_token);

  ContentNode* root = page_content.mutable_root_node();
  SetNodeID(root, 1);

  ContentNode* child1 = root->add_children_nodes();
  SetNodeID(child1, 2);

  ContentNode* target_child = root->add_children_nodes();
  const int target_node_id = 3;
  SetNodeID(target_child, target_node_id);

  std::optional<TargetNodeInfo> result =
      FindNodeWithID(page_content, main_doc_token, target_node_id);
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(), main_doc_token);
  EXPECT_EQ(result->node, target_child);
}

TEST(FindNodeWithIDTest, TargetInsideIframe) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetNodeID(root, 1);

  // Setup the iframe node in the main document.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetNodeID(iframe_node_in_main_doc, 2);

  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Setup the content *inside* the iframe.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();
  SetNodeID(iframe_internal_root, 3);

  ContentNode* target_node_in_iframe =
      iframe_internal_root->add_children_nodes();
  const int target_node_id = 4;
  SetNodeID(target_node_in_iframe, target_node_id);

  std::optional<TargetNodeInfo> result =
      FindNodeWithID(page_content, iframe_internal_token, target_node_id);
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(),
            iframe_internal_token);
  EXPECT_EQ(result->node, target_node_in_iframe);
}

TEST(FindNodeWithIDTest, TargetInsideNestedIframe) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetNodeID(root, 1);

  // Outer iframe
  ContentNode* outer_iframe_node = root->add_children_nodes();
  SetNodeID(outer_iframe_node, 2);
  DocumentIdentifier outer_iframe_doc_id;
  const std::string outer_iframe_token = "outer_iframe_doc";
  outer_iframe_doc_id.set_serialized_token(outer_iframe_token);
  SetIframeData(outer_iframe_node, outer_iframe_doc_id);

  ContentNode* outer_iframe_root = outer_iframe_node->add_children_nodes();
  SetNodeID(outer_iframe_root, 3);

  // Inner iframe
  ContentNode* inner_iframe_node = outer_iframe_root->add_children_nodes();
  SetNodeID(inner_iframe_node, 4);
  DocumentIdentifier inner_iframe_doc_id;
  const std::string inner_iframe_token = "inner_iframe_doc";
  inner_iframe_doc_id.set_serialized_token(inner_iframe_token);
  SetIframeData(inner_iframe_node, inner_iframe_doc_id);

  ContentNode* inner_iframe_root = inner_iframe_node->add_children_nodes();
  SetNodeID(inner_iframe_root, 5);

  // Target node
  ContentNode* target_node = inner_iframe_root->add_children_nodes();
  const int target_node_id = 6;
  SetNodeID(target_node, target_node_id);

  std::optional<TargetNodeInfo> result =
      FindNodeWithID(page_content, inner_iframe_token, target_node_id);
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->document_identifier.serialized_token(), inner_iframe_token);
  EXPECT_EQ(result->node, target_node);
}

TEST(FindNodeWithIDTest, SameNodeIDInDifferentDocuments) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();
  SetNodeID(root, 1);

  // Node in the main document with the target ID.
  ContentNode* main_doc_node = root->add_children_nodes();
  const int target_node_id = 123;
  SetNodeID(main_doc_node, target_node_id);

  // Iframe setup
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  SetNodeID(iframe_node_in_main_doc, 2);
  DocumentIdentifier iframe_doc_id;
  const std::string iframe_token = "iframe_doc";
  iframe_doc_id.set_serialized_token(iframe_token);
  SetIframeData(iframe_node_in_main_doc, iframe_doc_id);

  ContentNode* iframe_root = iframe_node_in_main_doc->add_children_nodes();
  SetNodeID(iframe_root, 3);

  // Node in the iframe with the same target ID.
  ContentNode* iframe_node = iframe_root->add_children_nodes();
  SetNodeID(iframe_node, target_node_id);

  // Search in main document.
  std::optional<TargetNodeInfo> result_main =
      FindNodeWithID(page_content, "main_doc", target_node_id);
  EXPECT_TRUE(result_main.has_value());
  EXPECT_EQ(result_main->document_identifier.serialized_token(), "main_doc");
  EXPECT_EQ(result_main->node, main_doc_node);

  // Search in iframe document.
  std::optional<TargetNodeInfo> result_iframe =
      FindNodeWithID(page_content, iframe_token, target_node_id);
  EXPECT_TRUE(result_iframe.has_value());
  EXPECT_EQ(result_iframe->document_identifier.serialized_token(),
            iframe_token);
  EXPECT_EQ(result_iframe->node, iframe_node);

  // Search with a non-existent document identifier.
  std::optional<TargetNodeInfo> result_wrong_doc =
      FindNodeWithID(page_content, "wrong_doc", target_node_id);
  EXPECT_EQ(result_wrong_doc, std::nullopt);
}

TEST_F(PageContentProtoUtilTest, VisitContentNodes) {
  AnnotatedPageContent page_content;
  page_content.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main_doc");

  ContentNode* root = page_content.mutable_root_node();

  // Setup the iframe node in the main document.
  ContentNode* iframe_node_in_main_doc = root->add_children_nodes();
  DocumentIdentifier iframe_internal_doc_id;
  const std::string iframe_internal_token = "iframe_doc";
  iframe_internal_doc_id.set_serialized_token(iframe_internal_token);
  SetIframeData(iframe_node_in_main_doc, iframe_internal_doc_id);

  // Setup the content *inside* the iframe.
  ContentNode* iframe_internal_root =
      iframe_node_in_main_doc->add_children_nodes();

  // Add form_control_node as a child node of iframe_internal_root.
  ContentNode* form_control_node = iframe_internal_root->add_children_nodes();

  ContentAttributes* form_control_node_attributes =
      form_control_node->mutable_content_attributes();
  form_control_node_attributes->set_attribute_type(
      proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  std::vector<const proto::ContentNode*> visited_nodes;
  std::vector<std::string> visited_docs;
  VisitContentNodes(page_content.root_node(), "main_doc",
                    [&](const optimization_guide::proto::ContentNode& node,
                        std::string_view document_identifier) {
                      visited_nodes.push_back(&node);
                      visited_docs.emplace_back(document_identifier);
                    });

  // Expect 4 nodes: main_root, iframe_node_in_main_doc, iframe_internal_root,
  // and form_control_node.
  ASSERT_EQ(visited_nodes.size(), 4u);
  EXPECT_EQ(visited_nodes[0], root);
  EXPECT_EQ(visited_nodes[1], iframe_node_in_main_doc);
  EXPECT_EQ(visited_nodes[2], iframe_internal_root);
  EXPECT_EQ(visited_nodes[3], &iframe_internal_root->children_nodes(0));

  ASSERT_EQ(visited_docs.size(), 4u);
  EXPECT_EQ(visited_docs[0], "main_doc");
  EXPECT_EQ(visited_docs[1], "main_doc");
  EXPECT_EQ(visited_docs[2], "iframe_doc");
  EXPECT_EQ(visited_docs[3], "iframe_doc");

  // Do a similar exercise with mutable nodes.
  std::vector<proto::ContentNode*> visited_mutable_nodes;
  VisitContentNodes(*page_content.mutable_root_node(), "main_doc",
                    [&](optimization_guide::proto::ContentNode& node,
                        std::string_view document_identifier) {
                      visited_mutable_nodes.push_back(&node);
                    });
  EXPECT_EQ(visited_mutable_nodes.size(), 4u);
}

TEST_F(PageContentProtoUtilTestWithWebContents,
       ConvertFormControlDataWithAutofillAnnotations) {
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  auto root_content = CreatePageContent();
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "some value";
  root_content->root_node->children_nodes.emplace_back(
      std::move(form_control_node));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(root_content);

  auto provider =
      std::make_unique<testing::NiceMock<MockAutofillAnnotationsProvider>>();
  AutofillFieldMetadata metadata;
  metadata.section_id = 12345;
  metadata.coarse_field_type = proto::COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD;
  EXPECT_CALL(*provider, GetAutofillFieldData)
      .WillOnce(testing::Return(metadata));
  AutofillAnnotationsProvider::SetFor(web_contents_.get(), std::move(provider));

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        if (token == main_frame_token_.frame_token) {
          RenderFrameInfo render_frame_info;
          render_frame_info.global_frame_token = main_frame_token_;
          render_frame_info.source_origin =
              url::Origin::Create(GURL("https://example.com"));
          render_frame_info.url = GURL("https://example.com");
          render_frame_info.serialized_server_token =
              DocumentIdentifierUserData::GetOrCreateForCurrentDocument(rfh)
                  ->serialized_token();
          return render_frame_info;
        }
        return std::nullopt;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_TRUE(ConvertAIPageContentToProto(
                  blink::mojom::AIPageContentOptions::New(), main_frame_token_,
                  page_content_map, get_render_frame_info, frame_token_set,
                  page_content)
                  .has_value());

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& form_control_data_proto = page_content.proto.root_node()
                                            .children_nodes(0)
                                            .content_attributes()
                                            .form_control_data();
  EXPECT_EQ(form_control_data_proto.autofill_section_id(), 12345u);
  ASSERT_EQ(form_control_data_proto.coarse_autofill_field_type_size(), 1);
  EXPECT_EQ(form_control_data_proto.coarse_autofill_field_type(0),
            proto::COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD);
}

TEST_F(PageContentProtoUtilTestWithWebContents,
       CompromisedRendererIframeNotChild) {
  content::RenderFrameHost* main_rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* child_rfh1 =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("child1");
  child_rfh1 = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://child1.com"), child_rfh1);
  content::RenderFrameHost* child_rfh2 =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("child2");
  child_rfh2 = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://child2.com"), child_rfh2);

  // child1 and child2 must be RemoteFrameTokens from the perspective of the
  // frame that includes them to trigger cross-frame recursion.
  blink::RemoteFrameToken child1_remote_token(
      child_rfh1->GetFrameToken().value());
  blink::RemoteFrameToken child2_remote_token(
      child_rfh2->GetFrameToken().value());

  auto child1_token = child_rfh1->GetGlobalFrameToken();

  // child1 claims child2 is its child.
  auto child1_content = CreatePageContent();

  auto child1_frame_data = MakeFrameDataForTest();
  child1_content->frame_data = std::move(child1_frame_data);

  auto malicious_iframe_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe);
  auto iframe_data = blink::mojom::AIPageContentIframeData::New();
  iframe_data->frame_token = child2_remote_token;

  malicious_iframe_node->content_attributes->iframe_data =
      std::move(iframe_data);

  child1_content->root_node->children_nodes.emplace_back(
      std::move(malicious_iframe_node));

  // We need a page_content_map that includes both main frame and child1.
  AIPageContentMap page_content_map;
  auto root_content = CreatePageContent();
  root_content->root_node->children_nodes.emplace_back(
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe));

  auto main_frame_data = MakeFrameDataForTest();
  root_content->frame_data = std::move(main_frame_data);

  auto main_iframe_data = blink::mojom::AIPageContentIframeData::New();
  main_iframe_data->frame_token = child1_remote_token;

  root_content->root_node->children_nodes.back()
      ->content_attributes->iframe_data = std::move(main_iframe_data);

  page_content_map[main_frame_token_] = std::move(root_content);
  page_content_map[child1_token] = std::move(child1_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        content::RenderFrameHost* rfh = nullptr;
        if (token == main_frame_token_.frame_token) {
          rfh = main_rfh;
        } else if (token == child1_remote_token) {
          rfh = child_rfh1;
        } else if (token == child2_remote_token) {
          rfh = child_rfh2;
        }
        if (!rfh) {
          return std::nullopt;
        }
        RenderFrameInfo render_frame_info;
        render_frame_info.global_frame_token = rfh->GetGlobalFrameToken();
        render_frame_info.source_origin = rfh->GetLastCommittedOrigin();
        render_frame_info.url = rfh->GetLastCommittedURL();
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  AIPageContentResult page_content;
  FrameTokenSet frame_token_set;
  EXPECT_THAT(
      ConvertAIPageContentToProto(blink::mojom::AIPageContentOptions::New(),
                                  main_frame_token_, page_content_map,
                                  get_render_frame_info, frame_token_set,
                                  page_content),
      base::test::ErrorIs(AIPageContentError{
          AIPageContentExtractionStatus::kIframeNotChildOfCurrentFrame,
          "compromised renderer: iframe is not a child of the current frame"}));
}

struct AutofillRedactionFeatureState {
  bool enable_credit_card_redaction = false;
  bool enable_otp_redaction = false;
};

class PageContentProtoUtilAutofillRedactionTest
    : public PageContentProtoUtilTestWithWebContents,
      public testing::WithParamInterface<AutofillRedactionFeatureState> {
 public:
  bool ShouldEnableCreditCardRedaction() const {
    return GetParam().enable_credit_card_redaction;
  }

  bool ShouldEnableOtpRedaction() const {
    return GetParam().enable_otp_redaction;
  }

  void InitializeFeatureList(
      base::test::ScopedFeatureList& scoped_feature_list) {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    // The test params define which Autofill redaction features are enabled.
    if (ShouldEnableCreditCardRedaction()) {
      enabled_features.push_back(
          features::kAnnotatedPageContentAutofillCreditCardRedactions);
    } else {
      disabled_features.push_back(
          features::kAnnotatedPageContentAutofillCreditCardRedactions);
    }
    if (ShouldEnableOtpRedaction()) {
      enabled_features.push_back(
          features::kAnnotatedPageContentAutofillOtpRedactions);
    } else {
      disabled_features.push_back(
          features::kAnnotatedPageContentAutofillOtpRedactions);
    }

    // This must be enabled for any Autofill signals to be processed.
    enabled_features.push_back(
        features::kAnnotatedPageContentWithAutofillAnnotations);

    scoped_feature_list.InitWithFeatures(enabled_features, disabled_features);
  }

 protected:
  AIPageContentResult ConvertFormControlDataWithAutofill(
      blink::mojom::AIPageContentNodePtr form_control_node,
      AutofillFieldRedactionReason mock_redaction_reason =
          AutofillFieldRedactionReason::kShouldRedactForPayments) {
    base::test::ScopedFeatureList scoped_feature_list;
    InitializeFeatureList(scoped_feature_list);

    content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
    CHECK(rfh);

    auto provider =
        std::make_unique<testing::NiceMock<MockAutofillAnnotationsProvider>>();
    AutofillFieldMetadata metadata;
    metadata.redaction_reason = mock_redaction_reason;
    EXPECT_CALL(*provider, GetAutofillFieldData)
        .WillOnce(testing::Return(metadata));
    AutofillAnnotationsProvider::SetFor(web_contents_.get(),
                                        std::move(provider));

    // Mirror production more closely by always requesting screenshot redaction
    // data when the matching Autofill redaction feature is enabled. Some tests
    // assert the exact redaction box and provide their own geometry. The rest
    // only care that conversion succeeds, so give them a default box.
    if (!form_control_node->content_attributes->geometry) {
      form_control_node->content_attributes->geometry =
          blink::mojom::AIPageContentGeometry::New();
      form_control_node->content_attributes->geometry->visible_bounding_box =
          gfx::Rect(1, 2, 3, 4);
    }

    auto root_content = CreatePageContent();
    root_content->root_node->children_nodes.emplace_back(
        std::move(form_control_node));

    auto options = blink::mojom::AIPageContentOptions::New();
    options->mode = blink::mojom::AIPageContentMode::kActionableElements;
    options->include_sensitive_payments_for_redaction =
        ShouldEnableCreditCardRedaction();
    options->include_otps_for_redaction = ShouldEnableOtpRedaction();

    AIPageContentResult page_content;
    EXPECT_TRUE(ConvertAIPageContentToProtoWithOptions(
                    root_content, page_content, std::move(options),
                    GURL("https://example.com"), main_frame_token_)
                    .has_value());
    return page_content;
  }
};

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsPaymentFields) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "4111111111111111";

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& content_attributes_proto =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  const auto& form_control_data_proto =
      content_attributes_proto.form_control_data();
  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
    EXPECT_TRUE(form_control_data_proto.field_value().empty());
  } else {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(form_control_data_proto.field_value(), "4111111111111111");
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_DoesNotRedactEmptyPaymentFields) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value = "";

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& content_attributes_proto =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  const auto& form_control_data_proto =
      content_attributes_proto.form_control_data();
  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_UNREDACTED_EMPTY_PAYMENT_FIELD);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_UNREDACTED_EMPTY_PAYMENT_FIELD);
  } else {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  }
  EXPECT_TRUE(form_control_data_proto.field_value().empty());
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsOtpFields) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "123456";

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForOtp);

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& content_attributes_proto =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  const auto& form_control_data_proto =
      content_attributes_proto.form_control_data();
  if (ShouldEnableOtpRedaction()) {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_OTP);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_OTP);
    EXPECT_TRUE(form_control_data_proto.field_value().empty());
  } else {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(form_control_data_proto.field_value(), "123456");
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_DoesNotRedactEmptyOtpFields) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value = "";

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForOtp);

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& content_attributes_proto =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  const auto& form_control_data_proto =
      content_attributes_proto.form_control_data();
  if (ShouldEnableOtpRedaction()) {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_UNREDACTED_EMPTY_OTP_FIELD);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_UNREDACTED_EMPTY_OTP_FIELD);
  } else {
    EXPECT_EQ(form_control_data_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
    EXPECT_EQ(content_attributes_proto.redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  }
  EXPECT_TRUE(form_control_data_proto.field_value().empty());
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsOtpChildren) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "654321";
  form_control_node->content_attributes->dom_node_id = 1;
  form_control_node->children_nodes.emplace_back(
      CreateTextNode("otp child text", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0)));

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForOtp);

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& form_control_node_proto =
      page_content.proto.root_node().children_nodes(0);
  if (ShouldEnableOtpRedaction()) {
    // Child text under redacted OTP fields must be removed so no OTP-adjacent
    // sensitive strings leak.
    EXPECT_EQ(form_control_node_proto.children_nodes_size(), 0);
    EXPECT_EQ(form_control_node_proto.content_attributes().redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_OTP);
  } else {
    EXPECT_EQ(form_control_node_proto.children_nodes_size(), 1);
    EXPECT_EQ(form_control_node_proto.content_attributes().redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  }
}

TEST_P(
    PageContentProtoUtilAutofillRedactionTest,
    ConvertFormControlDataWithAutofill_CollectsSensitivePaymentBoundingBoxes) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "4111111111111111";
  form_control_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  form_control_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 20, 30, 40);

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  if (ShouldEnableCreditCardRedaction()) {
    ASSERT_EQ(page_content.visible_bounding_boxes_for_redaction.size(), 1u);
    EXPECT_EQ(page_content.visible_bounding_boxes_for_redaction.front(),
              gfx::Rect(10, 20, 30, 40));
  } else {
    EXPECT_TRUE(page_content.visible_bounding_boxes_for_redaction.empty());
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_CollectsOtpBoundingBoxes) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "123456";
  form_control_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  form_control_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(100, 200, 300, 400);

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForOtp);

  if (ShouldEnableOtpRedaction()) {
    ASSERT_EQ(page_content.visible_bounding_boxes_for_redaction.size(), 1u);
    EXPECT_EQ(page_content.visible_bounding_boxes_for_redaction.front(),
              gfx::Rect(100, 200, 300, 400));
  } else {
    EXPECT_TRUE(page_content.visible_bounding_boxes_for_redaction.empty());
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsChildren) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->form_control_data->field_value =
      "some value";
  form_control_node->content_attributes->dom_node_id = 1;
  form_control_node->children_nodes.emplace_back(
      CreateTextNode("child text", blink::mojom::AIPageContentTextSize::kM,
                     /*has_emphasis=*/false, MakeRgbColor(0, 0, 0)));

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& form_control_node_proto =
      page_content.proto.root_node().children_nodes(0);

  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_EQ(form_control_node_proto.children_nodes_size(), 0);
    EXPECT_EQ(form_control_node_proto.content_attributes().redaction_decision(),
              proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
  } else {
    EXPECT_EQ(form_control_node_proto.children_nodes_size(), 1);
    EXPECT_EQ(form_control_node_proto.content_attributes().redaction_decision(),
              proto::REDACTION_DECISION_NO_REDACTION_NECESSARY);
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsOrphanFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitializeFeatureList(scoped_feature_list);

  content::RenderFrameHost* main_rfh = web_contents_->GetPrimaryMainFrame();

  // Create an orphan frame using a real subframe RFH.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
  auto orphan_frame_token = subframe->GetGlobalFrameToken();

  auto provider =
      std::make_unique<testing::NiceMock<MockAutofillAnnotationsProvider>>();
  AutofillFieldMetadata metadata;
  metadata.redaction_reason =
      AutofillFieldRedactionReason::kShouldRedactForPayments;
  // We use dom_node_id 123 for the sensitive field in the orphan.
  EXPECT_CALL(*provider, GetAutofillFieldData(testing::_, 123, testing::_))
      .WillRepeatedly(testing::Return(metadata));
  AutofillAnnotationsProvider::SetFor(web_contents_.get(), std::move(provider));

  auto root_content = CreatePageContent();
  // root_content is empty (no children), simulating a compromised main frame
  // renderer.

  auto orphan_content = CreatePageContent();
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->dom_node_id = 123;
  form_control_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  form_control_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 20, 30, 40);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->field_value =
      "sensitive value";
  orphan_content->root_node->children_nodes.emplace_back(
      std::move(form_control_node));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(root_content);
  page_content_map[orphan_frame_token] = std::move(orphan_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token == main_frame_token_.frame_token) {
          render_frame_info.global_frame_token = main_frame_token_;
        } else if (token == orphan_frame_token.frame_token) {
          render_frame_info.global_frame_token = orphan_frame_token;
        } else {
          return std::nullopt;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  auto options = blink::mojom::AIPageContentOptions::New();
  options->mode = blink::mojom::AIPageContentMode::kActionableElements;
  options->include_sensitive_payments_for_redaction =
      ShouldEnableCreditCardRedaction();
  options->include_otps_for_redaction = ShouldEnableOtpRedaction();

  AIPageContentResult result;
  FrameTokenSet frame_token_set;
  ASSERT_TRUE(ConvertAIPageContentToProto(
                  std::move(options), main_frame_token_, page_content_map,
                  get_render_frame_info, frame_token_set, result)
                  .has_value());

  if (ShouldEnableCreditCardRedaction()) {
    ASSERT_EQ(result.visible_bounding_boxes_for_redaction.size(), 1u);
    EXPECT_EQ(result.visible_bounding_boxes_for_redaction[0],
              gfx::Rect(10, 20, 30, 40));
  } else {
    EXPECT_TRUE(result.visible_bounding_boxes_for_redaction.empty());
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertFormControlDataWithAutofill_RedactsOrphanFrameNestedLocalIframe) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitializeFeatureList(scoped_feature_list);

  content::RenderFrameHost* main_rfh = web_contents_->GetPrimaryMainFrame();

  // Create an orphan frame using a real subframe RFH.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
  auto orphan_frame_token = subframe->GetGlobalFrameToken();

  // Create a nested subframe inside the orphan frame.
  content::RenderFrameHost* nested_subframe =
      content::RenderFrameHostTester::For(subframe)->AppendChild(
          "nested_subframe");
  auto nested_frame_token = nested_subframe->GetGlobalFrameToken();

  auto provider =
      std::make_unique<testing::NiceMock<MockAutofillAnnotationsProvider>>();
  AutofillFieldMetadata metadata;
  metadata.redaction_reason =
      AutofillFieldRedactionReason::kShouldRedactForPayments;
  // We use dom_node_id 123. Crucially, the AutofillAnnotationsProvider must be
  // called with the nested subframe's token context, NOT the orphan root
  // frame's token context.
  EXPECT_CALL(*provider, GetAutofillFieldData(
                             testing::Property(
                                 &content::RenderFrameHost::GetGlobalFrameToken,
                                 nested_frame_token),
                             123, testing::_))
      .WillRepeatedly(testing::Return(metadata));
  AutofillAnnotationsProvider::SetFor(web_contents_.get(), std::move(provider));

  auto root_content = CreatePageContent();
  // root_content is empty (no children), simulating a compromised main frame.

  auto orphan_content = CreatePageContent();
  // Inside the orphan_content root node, we add an iframe node pointing to the
  // nested subframe.
  auto iframe_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kIframe);
  iframe_node->content_attributes->iframe_data =
      blink::mojom::AIPageContentIframeData::New();
  // Using a RemoteFrameToken for simplicity of layout representation
  iframe_node->content_attributes->iframe_data->frame_token =
      blink::RemoteFrameToken(nested_frame_token.frame_token.value());

  // The child elements of the iframe represent the document content of the
  // nested subframe
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->dom_node_id = 123;
  form_control_node->content_attributes->geometry =
      blink::mojom::AIPageContentGeometry::New();
  form_control_node->content_attributes->geometry->visible_bounding_box =
      gfx::Rect(10, 20, 30, 40);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->field_value =
      "sensitive value";

  iframe_node->children_nodes.emplace_back(std::move(form_control_node));
  orphan_content->root_node->children_nodes.emplace_back(
      std::move(iframe_node));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token_] = std::move(root_content);
  page_content_map[orphan_frame_token] = std::move(orphan_content);

  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int, blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        if (token.value() == main_frame_token_.frame_token.value()) {
          render_frame_info.global_frame_token = main_frame_token_;
        } else if (token.value() == orphan_frame_token.frame_token.value()) {
          render_frame_info.global_frame_token = orphan_frame_token;
        } else if (token.value() == nested_frame_token.frame_token.value()) {
          render_frame_info.global_frame_token = nested_frame_token;
        } else {
          return std::nullopt;
        }
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        return render_frame_info;
      });

  auto options = blink::mojom::AIPageContentOptions::New();
  options->mode = blink::mojom::AIPageContentMode::kActionableElements;
  options->include_sensitive_payments_for_redaction =
      ShouldEnableCreditCardRedaction();
  options->include_otps_for_redaction = ShouldEnableOtpRedaction();

  AIPageContentResult result;
  FrameTokenSet frame_token_set;
  ASSERT_TRUE(ConvertAIPageContentToProto(
                  std::move(options), main_frame_token_, page_content_map,
                  get_render_frame_info, frame_token_set, result)
                  .has_value());

  if (ShouldEnableCreditCardRedaction()) {
    ASSERT_EQ(result.visible_bounding_boxes_for_redaction.size(), 1u);
    EXPECT_EQ(result.visible_bounding_boxes_for_redaction[0],
              gfx::Rect(10, 20, 30, 40));
  } else {
    EXPECT_TRUE(result.visible_bounding_boxes_for_redaction.empty());
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContentProtoUtilAutofillRedactionTest,
                         testing::Values(
                             AutofillRedactionFeatureState{
                                 .enable_credit_card_redaction = false,
                                 .enable_otp_redaction = false,
                             },
                             AutofillRedactionFeatureState{
                                 .enable_credit_card_redaction = false,
                                 .enable_otp_redaction = true,
                             },
                             AutofillRedactionFeatureState{
                                 .enable_credit_card_redaction = true,
                                 .enable_otp_redaction = false,
                             },
                             AutofillRedactionFeatureState{
                                 .enable_credit_card_redaction = true,
                                 .enable_otp_redaction = true,
                             }));

TEST_F(PageContentProtoUtilTest, ScriptToolsFilteredByRenderFrameInfo) {
  auto main_frame_token = CreateFrameToken();
  auto root_content = CreatePageContent();
  auto tool = blink::mojom::ScriptTool::New();
  tool->name = "forged_tool";
  tool->natural_language_properties =
      blink::mojom::NaturalLanguageProperties::New();
  tool->natural_language_properties->description = "forged description";
  tool->natural_language_properties->annotations =
      blink::mojom::ScriptToolAnnotations::New();
  root_content->frame_data->script_tools.push_back(std::move(tool));

  AIPageContentMap page_content_map;
  page_content_map[main_frame_token] = std::move(root_content);

  bool allow_script_tools = false;
  auto get_render_frame_info = base::BindLambdaForTesting(
      [&](int child_process_id,
          blink::FrameToken token) -> std::optional<RenderFrameInfo> {
        RenderFrameInfo render_frame_info;
        render_frame_info.global_frame_token = main_frame_token;
        render_frame_info.source_origin =
            url::Origin::Create(GURL("https://example.com"));
        render_frame_info.url = GURL("https://example.com");
        render_frame_info.serialized_server_token = token.ToString();
        render_frame_info.script_tools_are_allowed = allow_script_tools;
        return render_frame_info;
      });

  {
    AIPageContentResult page_content;
    FrameTokenSet frame_token_set;
    ASSERT_TRUE(ConvertAIPageContentToProto(
                    blink::mojom::AIPageContentOptions::New(), main_frame_token,
                    page_content_map, get_render_frame_info, frame_token_set,
                    page_content)
                    .has_value());
    EXPECT_TRUE(page_content.proto.main_frame_data().script_tools().empty());
  }

  allow_script_tools = true;
  {
    AIPageContentResult page_content;
    FrameTokenSet frame_token_set;
    ASSERT_TRUE(ConvertAIPageContentToProto(
                    blink::mojom::AIPageContentOptions::New(), main_frame_token,
                    page_content_map, get_render_frame_info, frame_token_set,
                    page_content)
                    .has_value());
    ASSERT_EQ(page_content.proto.main_frame_data().script_tools().size(), 1);
    EXPECT_EQ(page_content.proto.main_frame_data().script_tools(0).name(),
              "forged_tool");
  }
}

// Tests that `AIPageContentRangeData` fields (`min_value`, `max_value`,
// `current_value`, and `step`) are converted to `RangeData` proto fields.
TEST_F(PageContentProtoUtilTest, ConvertRangeData) {
  auto root_content = CreatePageContent();
  auto slider_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  slider_node->content_attributes->aria_role = ax::mojom::Role::kSlider;
  slider_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  slider_node->content_attributes->range_data->min_value = 0.0;
  slider_node->content_attributes->range_data->max_value = 100.0;
  slider_node->content_attributes->range_data->current_value = 45.0;
  slider_node->content_attributes->range_data->step = 5.0;
  root_content->root_node->children_nodes.emplace_back(std::move(slider_node));

  AIPageContentResult page_content;
  ASSERT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& attrs =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  ASSERT_TRUE(attrs.has_range_data());
  EXPECT_TRUE(attrs.range_data().has_min_value());
  EXPECT_EQ(attrs.range_data().min_value(), 0.0);
  EXPECT_EQ(attrs.range_data().max_value(), 100.0);
  EXPECT_EQ(attrs.range_data().current_value(), 45.0);
  EXPECT_EQ(attrs.range_data().step(), 5.0);
}

// Tests that `IsValidRangeData()` and `ConvertRangeData()` reject non-finite
// doubles, non-positive `step`, inverted bounds (`max_value < min_value`), and
// empty `RangeData`, while allowing equal bounds (`max_value == min_value`).
TEST_F(PageContentProtoUtilTest, ConvertRangeData_RejectsInvalidRangeData) {
  auto root_content = CreatePageContent();

  auto nan_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  nan_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  nan_node->content_attributes->range_data->min_value =
      std::numeric_limits<double>::quiet_NaN();
  nan_node->content_attributes->range_data->max_value =
      std::numeric_limits<double>::infinity();
  nan_node->content_attributes->range_data->current_value =
      -std::numeric_limits<double>::infinity();
  nan_node->content_attributes->range_data->step = 0.0;
  EXPECT_FALSE(IsValidRangeData(*nan_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(std::move(nan_node));

  auto negative_step_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  negative_step_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  negative_step_node->content_attributes->range_data->min_value = 0.0;
  negative_step_node->content_attributes->range_data->step = -1.0;
  EXPECT_FALSE(
      IsValidRangeData(*negative_step_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(
      std::move(negative_step_node));

  auto inf_step_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  inf_step_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  inf_step_node->content_attributes->range_data->min_value = 0.0;
  inf_step_node->content_attributes->range_data->step =
      std::numeric_limits<double>::infinity();
  EXPECT_FALSE(
      IsValidRangeData(*inf_step_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(
      std::move(inf_step_node));

  auto inverted_bounds_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  inverted_bounds_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  inverted_bounds_node->content_attributes->range_data->min_value = 10.0;
  inverted_bounds_node->content_attributes->range_data->max_value = 5.0;
  EXPECT_FALSE(
      IsValidRangeData(*inverted_bounds_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(
      std::move(inverted_bounds_node));

  auto empty_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  empty_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  EXPECT_FALSE(IsValidRangeData(*empty_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(std::move(empty_node));

  auto equal_bounds_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kContainer);
  equal_bounds_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  equal_bounds_node->content_attributes->range_data->min_value = 10.0;
  equal_bounds_node->content_attributes->range_data->max_value = 10.0;
  equal_bounds_node->content_attributes->range_data->current_value = 10.0;
  EXPECT_TRUE(
      IsValidRangeData(*equal_bounds_node->content_attributes->range_data));
  root_content->root_node->children_nodes.emplace_back(
      std::move(equal_bounds_node));

  AIPageContentResult page_content;
  ASSERT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 6);
  for (int i = 0; i < 5; ++i) {
    EXPECT_FALSE(page_content.proto.root_node()
                     .children_nodes(i)
                     .content_attributes()
                     .has_range_data());
  }
  const auto& equal_attrs =
      page_content.proto.root_node().children_nodes(5).content_attributes();
  ASSERT_TRUE(equal_attrs.has_range_data());
  EXPECT_EQ(equal_attrs.range_data().min_value(), 10.0);
  EXPECT_EQ(equal_attrs.range_data().max_value(), 10.0);
  EXPECT_EQ(equal_attrs.range_data().current_value(), 10.0);
}

// Tests that Autofill redaction strips `current_value` on sensitive
// `<input type="number">` fields while preserving structural bounds and `step`.
TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertRangeDataWithAutofill_RedactsSensitiveNumberValue) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputNumber;
  form_control_node->content_attributes->form_control_data->field_value =
      "1234";
  form_control_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  form_control_node->content_attributes->range_data->min_value = 0.0;
  form_control_node->content_attributes->range_data->max_value = 9999.0;
  form_control_node->content_attributes->range_data->current_value = 1234.0;
  form_control_node->content_attributes->range_data->step = 1.0;

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& attrs =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  ASSERT_TRUE(attrs.has_range_data());
  EXPECT_TRUE(attrs.range_data().has_min_value());
  EXPECT_EQ(attrs.range_data().min_value(), 0.0);
  EXPECT_EQ(attrs.range_data().max_value(), 9999.0);
  EXPECT_EQ(attrs.range_data().step(), 1.0);
  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_FALSE(attrs.range_data().has_current_value());
  } else {
    EXPECT_TRUE(attrs.range_data().has_current_value());
    EXPECT_EQ(attrs.range_data().current_value(), 1234.0);
  }
}

// Tests that `range_data` is cleared entirely when Autofill redaction removes
// `current_value` and no other `RangeData` fields are populated.
TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertRangeDataWithAutofill_ClearsEmptyRangeDataWhenFullyRedacted) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputNumber;
  form_control_node->content_attributes->form_control_data->field_value =
      "1234";
  form_control_node->content_attributes->range_data =
      blink::mojom::AIPageContentRangeData::New();
  form_control_node->content_attributes->range_data->current_value = 1234.0;

  AIPageContentResult page_content =
      ConvertFormControlDataWithAutofill(std::move(form_control_node));

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& attrs =
      page_content.proto.root_node().children_nodes(0).content_attributes();
  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_FALSE(attrs.has_range_data());
  } else {
    ASSERT_TRUE(attrs.has_range_data());
    EXPECT_EQ(attrs.range_data().current_value(), 1234.0);
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertRedactedSensitiveValueFilledRefinesAutofillPaymentDecision) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->redaction_decision = blink::mojom::
      AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled;
  auto child_text =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  child_text->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  child_text->content_attributes->text_info->text_content = "secret";
  form_control_node->children_nodes.push_back(std::move(child_text));

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForPayments);

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& node = page_content.proto.root_node().children_nodes(0);
  const auto expected_decision =
      ShouldEnableCreditCardRedaction()
          ? proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD
          : proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD;
  EXPECT_EQ(node.content_attributes().redaction_decision(), expected_decision);
  EXPECT_EQ(node.content_attributes().form_control_data().redaction_decision(),
            expected_decision);
  EXPECT_TRUE(
      node.content_attributes().form_control_data().field_value().empty());
  EXPECT_EQ(node.children_nodes_size(), 0);
  if (ShouldEnableCreditCardRedaction()) {
    EXPECT_THAT(page_content.visible_bounding_boxes_for_redaction,
                testing::ElementsAre(gfx::Rect(1, 2, 3, 4)));
  }
}

TEST_P(PageContentProtoUtilAutofillRedactionTest,
       ConvertRedactedSensitiveValueFilledRefinesAutofillOtpDecision) {
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->redaction_decision = blink::mojom::
      AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled;

  AIPageContentResult page_content = ConvertFormControlDataWithAutofill(
      std::move(form_control_node),
      AutofillFieldRedactionReason::kShouldRedactForOtp);

  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& node = page_content.proto.root_node().children_nodes(0);
  const auto expected_decision =
      ShouldEnableOtpRedaction()
          ? proto::REDACTION_DECISION_REDACTED_IS_OTP
          : proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD;
  EXPECT_EQ(node.content_attributes().redaction_decision(), expected_decision);
  EXPECT_EQ(node.content_attributes().form_control_data().redaction_decision(),
            expected_decision);
  if (ShouldEnableOtpRedaction()) {
    EXPECT_THAT(page_content.visible_bounding_boxes_for_redaction,
                testing::ElementsAre(gfx::Rect(1, 2, 3, 4)));
  }
}

TEST_F(PageContentProtoUtilTest,
       ConvertRedactedSensitiveValueFilledFallsBackWithoutAutofillMetadata) {
  auto root_content = CreatePageContent();
  auto form_control_node =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kFormControl);
  form_control_node->content_attributes->form_control_data =
      blink::mojom::AIPageContentFormControlData::New();
  form_control_node->content_attributes->form_control_data->form_control_type =
      blink::mojom::FormControlType::kInputText;
  form_control_node->content_attributes->redaction_decision = blink::mojom::
      AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled;
  auto child_text =
      CreateContentNode(blink::mojom::AIPageContentAttributeType::kText);
  child_text->content_attributes->text_info =
      blink::mojom::AIPageContentTextInfo::New();
  child_text->content_attributes->text_info->text_content = "secret";
  form_control_node->children_nodes.push_back(std::move(child_text));
  root_content->root_node->children_nodes.emplace_back(
      std::move(form_control_node));

  AIPageContentResult page_content;
  ASSERT_TRUE(
      ConvertAIPageContentToProto(root_content, page_content).has_value());
  ASSERT_EQ(page_content.proto.root_node().children_nodes_size(), 1);
  const auto& node = page_content.proto.root_node().children_nodes(0);
  EXPECT_EQ(node.content_attributes().redaction_decision(),
            proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  EXPECT_EQ(node.content_attributes().form_control_data().redaction_decision(),
            proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  EXPECT_TRUE(
      node.content_attributes().form_control_data().field_value().empty());
  EXPECT_EQ(node.children_nodes_size(), 0);
}

}  // namespace
}  // namespace optimization_guide
