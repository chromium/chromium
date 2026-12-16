// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_hit_test.h"

#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "components/optimization_guide/core/page_content_proto_serializer.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

using optimization_guide::proto::AnnotatedPageContent;
using optimization_guide::proto::ContentAttributeType;
using optimization_guide::proto::ContentNode;
using optimization_guide::proto::SecurityOrigin;

// The page content's geometry is in device pixels; the tests use a 2x display.
constexpr float kScaleFactor = 2.0f;

// Sets up `node` as hit-testable content of `type` with `bounds`, in device
// pixels. A higher `z_order` is in front.
void InitNode(ContentNode* node,
              ContentAttributeType type,
              int dom_node_id,
              const gfx::Rect& bounds,
              int z_order) {
  auto* attributes = node->mutable_content_attributes();
  attributes->set_attribute_type(type);
  attributes->set_common_ancestor_dom_node_id(dom_node_id);
  auto* box = attributes->mutable_geometry()->mutable_visible_bounding_box();
  box->set_x(bounds.x());
  box->set_y(bounds.y());
  box->set_width(bounds.width());
  box->set_height(bounds.height());
  attributes->mutable_interaction_info()->set_document_scoped_z_order(z_order);
}

// Adds one of the boxes of a `node` that is laid out in several.
void AddFragment(ContentNode* node, const gfx::Rect& bounds) {
  auto* box = node->mutable_content_attributes()
                  ->mutable_geometry()
                  ->add_fragment_visible_bounding_boxes();
  box->set_x(bounds.x());
  box->set_y(bounds.y());
  box->set_width(bounds.width());
  box->set_height(bounds.height());
}

// The origin of the main document of the pages that the tests make.
url::Origin PageOrigin() {
  return url::Origin::Create(GURL("https://page.test"));
}

// `origin` as the page content records it.
SecurityOrigin Serialize(const url::Origin& origin) {
  SecurityOrigin serialized;
  optimization_guide::SecurityOriginSerializer::Serialize(origin, &serialized);
  return serialized;
}

// A page of 800x600 device pixels with a root node to add content to.
AnnotatedPageContent MakePage() {
  AnnotatedPageContent page;
  page.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("main-document");
  *page.mutable_main_frame_data()->mutable_security_origin() =
      Serialize(PageOrigin());
  InitNode(page.mutable_root_node(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT, 1,
           gfx::Rect(0, 0, 800, 600), 1);
  return page;
}

// Adds to `parent` an iframe at (100,100) of 400x400 device pixels, whose
// document is of `origin` and has a link with text at (120,120) of 100x40.
// Returns the iframe.
ContentNode* AddIframeWithLink(ContentNode* parent, const url::Origin& origin) {
  ContentNode* iframe = parent->add_children_nodes();
  InitNode(iframe, optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME, 20,
           gfx::Rect(100, 100, 400, 400), 2);
  auto* frame_data = iframe->mutable_content_attributes()
                         ->mutable_iframe_data()
                         ->mutable_frame_data();
  frame_data->mutable_document_identifier()->set_serialized_token(
      "iframe-document");
  *frame_data->mutable_security_origin() = Serialize(origin);
  // Z-orders are per document.
  ContentNode* iframe_root = iframe->add_children_nodes();
  InitNode(iframe_root, optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT, 1,
           gfx::Rect(100, 100, 400, 400), 1);
  ContentNode* link = iframe_root->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 5,
           gfx::Rect(120, 120, 100, 40), 2);
  link->add_children_nodes()
      ->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("In the frame");
  return iframe;
}

TEST(PointerHitTestTest, DescribesTheElementAtThePoint) {
  AnnotatedPageContent page = MakePage();
  ContentNode* image = page.mutable_root_node()->add_children_nodes();
  InitNode(image, optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE, 57,
           gfx::Rect(200, 100, 240, 360), 2);
  image->mutable_content_attributes()->set_label("Book cover");
  image->mutable_content_attributes()->mutable_image_data()->set_image_caption(
      "The Way of Kings");

  // (150, 100) DIP is (300, 200) in device pixels, inside the image. Its
  // bounds come back in DIPs.
  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(150, 100), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(*description, base::DictValue()
                              .Set("dom_node_id", 57)
                              .Set("document_id", "main-document")
                              .Set("type", "image")
                              .Set("label", "Book cover")
                              .Set("text", "The Way of Kings")
                              .Set("bounds", base::DictValue()
                                                 .Set("x", 100)
                                                 .Set("y", 50)
                                                 .Set("width", 120)
                                                 .Set("height", 180)));
}

// Pointing at the page's background (the document, or a container spanning
// most of the viewport) or outside the page is pointing at no element.
TEST(PointerHitTestTest, NothingAtThePoint) {
  AnnotatedPageContent page = MakePage();
  // Like the body: a plain container over nearly the whole viewport.
  InitNode(page.mutable_root_node()->add_children_nodes(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 2,
           gfx::Rect(16, 16, 768, 568), 2);
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(4, 4), kScaleFactor));
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(10, 10), kScaleFactor));
  EXPECT_FALSE(
      DescribeNodeAtPoint(page, gfx::PointF(1000, 1000), kScaleFactor));
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(10, 10), 0));
}

// An element's text is that of its descendants, in order, without the
// whitespace around it, cut to a length that is enough to recognize it by.
// Optional fields it lacks are left out.
TEST(PointerHitTestTest, TextComesFromDescendantsAndIsTruncated) {
  AnnotatedPageContent page = MakePage();
  ContentNode* paragraph = page.mutable_root_node()->add_children_nodes();
  InitNode(paragraph, optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
           10, gfx::Rect(0, 0, 400, 100), 2);
  // The text nodes are not hit-testable themselves here, so the paragraph is.
  // Indentation from the page's source does not use up the length.
  ContentNode* indentation = paragraph->add_children_nodes();
  indentation->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content(std::string(500, ' '));
  ContentNode* first = paragraph->add_children_nodes();
  first->mutable_content_attributes()->mutable_text_data()->set_text_content(
      "\n    Hello  ");
  ContentNode* second = paragraph->add_children_nodes();
  second->mutable_content_attributes()->mutable_text_data()->set_text_content(
      std::string(500, 'x'));

  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(20, 20), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(*description->FindString("type"), "paragraph");
  EXPECT_EQ(*description->FindString("text"), "Hello " + std::string(122, 'x'));
  EXPECT_FALSE(description->Find("label"));
}

// The hit test finds the innermost node, e.g. the text in a button; what is
// described is the link or form control it is part of.
TEST(PointerHitTestTest, PartOfAControlIsTheControl) {
  AnnotatedPageContent page = MakePage();
  ContentNode* button = page.mutable_root_node()->add_children_nodes();
  InitNode(button, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL,
           30, gfx::Rect(100, 100, 200, 80), 2);
  button->mutable_content_attributes()->set_label("Buy now");
  ContentNode* text = button->add_children_nodes();
  InitNode(text, optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 31,
           gfx::Rect(140, 120, 60, 40), 3);
  text->mutable_content_attributes()->mutable_text_data()->set_text_content(
      "Buy");

  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(80, 70), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 30);
  EXPECT_EQ(*description->FindString("type"), "form_control");
  EXPECT_EQ(*description->FindString("label"), "Buy now");
  EXPECT_EQ(*description->FindString("text"), "Buy");
}

// The page content's hit test goes by one box per node, and has a block in
// front of the content of all its lines but the last. Neither keeps a link in
// running text from being found.
TEST(PointerHitTestTest, LinkInRunningText) {
  AnnotatedPageContent page = MakePage();
  // A paragraph of two lines of 40 device pixels. A link is on the first.
  ContentNode* paragraph = page.mutable_root_node()->add_children_nodes();
  InitNode(paragraph, optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
           10, gfx::Rect(0, 0, 400, 80), 6);
  ContentNode* link = paragraph->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 12,
           gfx::Rect(100, 0, 80, 40), 2);
  InitNode(link->add_children_nodes(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 13,
           gfx::Rect(100, 0, 80, 40), 3);
  // Text after the link that wraps onto the second line. Its box is both
  // lines from edge to edge.
  ContentNode* wrapped = paragraph->add_children_nodes();
  InitNode(wrapped, optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 14,
           gfx::Rect(0, 0, 400, 80), 4);
  AddFragment(wrapped, gfx::Rect(180, 0, 220, 40));
  AddFragment(wrapped, gfx::Rect(0, 40, 240, 40));
  // A button after the text, on the second line.
  InitNode(paragraph->add_children_nodes(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL, 15,
           gfx::Rect(260, 40, 100, 40), 5);

  // On the link, which the paragraph is in front of. The link is described,
  // not its text.
  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(70, 10), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 12);

  // On the button, likewise.
  description = DescribeNodeAtPoint(page, gfx::PointF(150, 30), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 15);

  // On the wrapped text. What is not part of a link or control is described
  // as the page content's hit test finds it: here, as the paragraph.
  description = DescribeNodeAtPoint(page, gfx::PointF(50, 30), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 10);

  // Text that runs on to the paragraph's last line is in front of the
  // paragraph, and its box holds the link.
  wrapped->mutable_content_attributes()
      ->mutable_interaction_info()
      ->set_document_scoped_z_order(7);
  description = DescribeNodeAtPoint(page, gfx::PointF(70, 10), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 12);
}

// A link that wraps is found on each of its lines. Its box also holds what is
// next to it on those lines.
TEST(PointerHitTestTest, WrappedLink) {
  AnnotatedPageContent page = MakePage();
  // A paragraph of two lines of 40 device pixels: plain text, then a link
  // that starts on the first line and ends on the second.
  ContentNode* paragraph = page.mutable_root_node()->add_children_nodes();
  InitNode(paragraph, optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
           10, gfx::Rect(0, 0, 400, 80), 5);
  InitNode(paragraph->add_children_nodes(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 11,
           gfx::Rect(0, 0, 300, 40), 2);
  ContentNode* link = paragraph->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 20,
           gfx::Rect(0, 0, 400, 80), 3);
  AddFragment(link, gfx::Rect(300, 0, 100, 40));
  AddFragment(link, gfx::Rect(0, 40, 120, 40));

  // On each line of the link, which the paragraph is in front of.
  for (const gfx::PointF& point : {gfx::PointF(175, 10), gfx::PointF(30, 30)}) {
    std::optional<base::DictValue> description =
        DescribeNodeAtPoint(page, point, kScaleFactor);
    ASSERT_TRUE(description);
    EXPECT_EQ(description->FindInt("dom_node_id"), 20);
  }
  // On the plain text, which is in the link's box.
  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(50, 10), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 10);

  // A link that ends on the paragraph's last line is in front of the
  // paragraph.
  link->mutable_content_attributes()
      ->mutable_interaction_info()
      ->set_document_scoped_z_order(6);
  description = DescribeNodeAtPoint(page, gfx::PointF(175, 10), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 20);
  // TODO(crbug.com/596137853): On the plain text this should be the
  // paragraph. The page content's hit test finds the link there, by its box.
  description = DescribeNodeAtPoint(page, gfx::PointF(50, 10), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 20);
}

// An element in an iframe is identified by the iframe's document, and the
// frontmost element wins.
TEST(PointerHitTestTest, ElementInIframeHasItsDocumentsId) {
  AnnotatedPageContent page = MakePage();
  AddIframeWithLink(page.mutable_root_node(), PageOrigin());

  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 5);
  EXPECT_EQ(*description->FindString("document_id"), "iframe-document");
  EXPECT_EQ(*description->FindString("type"), "anchor");

  // Elsewhere in the iframe there is only its document.
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(200, 200), kScaleFactor));
}

// The model is not given the content of frames of other origins than the
// page's, so nothing in one is described: not the element at the point, and
// not its text as part of an element around the frame.
TEST(PointerHitTestTest, NothingFromFramesOfOtherOrigins) {
  AnnotatedPageContent page = MakePage();
  ContentNode* card = page.mutable_root_node()->add_children_nodes();
  InitNode(card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 10,
           gfx::Rect(80, 80, 440, 440), 2);
  card->add_children_nodes()
      ->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Sponsored");
  ContentNode* iframe =
      AddIframeWithLink(card, url::Origin::Create(GURL("https://other.test")));
  iframe->mutable_content_attributes()
      ->mutable_interaction_info()
      ->set_document_scoped_z_order(3);

  // On the link in the frame, and elsewhere in the frame.
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor));
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(200, 200), kScaleFactor));

  // On the card beside the frame: the card, without the frame's text.
  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(45, 45), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 10);
  EXPECT_EQ(*description->FindString("text"), "Sponsored");

  // Nor is the frame described where the card is in front of it, as a block
  // is of the content of all its lines but the last.
  auto* card_info =
      card->mutable_content_attributes()->mutable_interaction_info();
  card_info->set_document_scoped_z_order(4);
  description = DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(description->FindInt("dom_node_id"), 10);
  card_info->set_document_scoped_z_order(2);

  // A frame with an opaque origin, e.g. a sandboxed one of the page's own
  // site, or whose content was left out, is of another origin too.
  auto* iframe_data =
      iframe->mutable_content_attributes()->mutable_iframe_data();
  SecurityOrigin* frame_origin =
      iframe_data->mutable_frame_data()->mutable_security_origin();
  *frame_origin = Serialize(PageOrigin());
  EXPECT_TRUE(DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor));
  *frame_origin = Serialize(PageOrigin().DeriveNewOpaqueOrigin());
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor));
  iframe_data->mutable_redacted_frame_metadata();
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor));
  // So is one that nothing is known of, e.g. because it went away.
  iframe->mutable_content_attributes()->clear_iframe_data();
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(70, 70), kScaleFactor));
}

// The hit test looks in an open popup, e.g. a <select>'s, first. What is in it
// is described if the page's main document opened it, but not if a frame did,
// since the frame may be of another origin.
TEST(PointerHitTestTest, PopupIsDescribedIfTheMainDocumentOpenedIt) {
  AnnotatedPageContent page = MakePage();
  auto* popup = page.mutable_popup_window();
  popup->mutable_opener_document_id()->set_serialized_token("main-document");
  InitNode(popup->mutable_root_node(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT, 1,
           gfx::Rect(100, 100, 200, 200), 1);
  ContentNode* option = popup->mutable_root_node()->add_children_nodes();
  InitNode(option, optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 7,
           gfx::Rect(100, 100, 200, 40), 2);
  option->mutable_content_attributes()->mutable_text_data()->set_text_content(
      "Option");

  std::optional<base::DictValue> description =
      DescribeNodeAtPoint(page, gfx::PointF(60, 60), kScaleFactor);
  ASSERT_TRUE(description);
  EXPECT_EQ(*description->FindString("text"), "Option");

  popup->mutable_opener_document_id()->set_serialized_token("iframe-document");
  EXPECT_FALSE(DescribeNodeAtPoint(page, gfx::PointF(60, 60), kScaleFactor));
}

// Origins as the page content records them compare as the origins that they
// were serialized from do.
TEST(PointerHitTestTest, SameSecurityOriginAgreesWithUrlOrigin) {
  const url::Origin site = url::Origin::Create(GURL("https://a.test"));
  const url::Origin opaque;
  const std::vector<url::Origin> origins = {
      site,
      url::Origin::Create(GURL("https://a.test/path?query")),
      url::Origin::Create(GURL("https://a.test:444")),
      url::Origin::Create(GURL("http://a.test")),
      url::Origin::Create(GURL("https://sub.a.test")),
      url::Origin::Create(GURL("https://b.test")),
      url::Origin::Create(GURL("file:///tmp/page.html")),
      opaque,
      // A copy of an opaque origin is the same origin: it has its nonce.
      url::Origin(opaque),
      url::Origin(),
      site.DeriveNewOpaqueOrigin(),
      url::Origin::Create(GURL("data:text/html,page")),
  };
  for (const url::Origin& a : origins) {
    for (const url::Origin& b : origins) {
      EXPECT_EQ(IsSameSecurityOrigin(Serialize(a), Serialize(b)),
                a.IsSameOriginWith(b))
          << a << " and " << b;
    }
  }

  // An origin that was not recorded is the same as none, itself included.
  EXPECT_FALSE(IsSameSecurityOrigin(SecurityOrigin(), SecurityOrigin()));
  EXPECT_FALSE(IsSameSecurityOrigin(SecurityOrigin(), Serialize(site)));
  EXPECT_FALSE(IsSameSecurityOrigin(Serialize(site), SecurityOrigin()));
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaPicksSmallestCoveringContainerAndSkipsBackground) {
  AnnotatedPageContent page = MakePage();
  // Background wrapper > 50% of 800x600 viewport should be skipped.
  ContentNode* bg = page.mutable_root_node()->add_children_nodes();
  InitNode(bg, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 2,
           gfx::Rect(0, 0, 700, 500), 1);

  ContentNode* section = bg->add_children_nodes();
  InitNode(section, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 3,
           gfx::Rect(40, 40, 300, 200), 2);

  ContentNode* card = section->add_children_nodes();
  InitNode(card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 12,
           gfx::Rect(60, 60, 180, 140), 3);
  ContentNode* btn = card->add_children_nodes();
  InitNode(btn, optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL, 13,
           gfx::Rect(70, 70, 40, 20), 4);
  card->add_children_nodes()
      ->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Card summary");

  // Area covering (70, 70, 160, 120) px sits wholly inside `card`, while `btn`
  // overlaps < 5%. Should return `card` (smallest covering non-background).
  std::optional<base::DictValue> hit =
      DescribeNodeForArea(page, gfx::RectF(35, 35, 80, 60), kScaleFactor);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->FindInt("dom_node_id"), 12);
  EXPECT_EQ(hit->FindStr("document_id"), "main-document");
  EXPECT_EQ(hit->FindStr("text"), "Card summary");

  // Overlap under 70% falls back to nothing if no outer non-background covers.
  EXPECT_FALSE(
      DescribeNodeForArea(page, gfx::RectF(170, 120, 100, 80), kScaleFactor));
}

TEST(PointerHitTestTest, DescribeNodeForAreaRespectsCrossOriginIframeBoundary) {
  AnnotatedPageContent page = MakePage();
  ContentNode* iframe =
      AddIframeWithLink(page.mutable_root_node(),
                        url::Origin::Create(GURL("https://other.test")));

  EXPECT_FALSE(
      DescribeNodeForArea(page, gfx::RectF(60, 60, 50, 20), kScaleFactor));

  *iframe->mutable_content_attributes()
       ->mutable_iframe_data()
       ->mutable_frame_data()
       ->mutable_security_origin() = Serialize(PageOrigin());
  std::optional<base::DictValue> same_origin =
      DescribeNodeForArea(page, gfx::RectF(60, 60, 50, 20), kScaleFactor);
  ASSERT_TRUE(same_origin);
  EXPECT_EQ(same_origin->FindStr("document_id"), "iframe-document");
  EXPECT_EQ(same_origin->FindStr("text"), "In the frame");
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaPrefersHigherZOrderAndBlocksCrossOriginOcclusion) {
  AnnotatedPageContent page = MakePage();
  ContentNode* card = page.mutable_root_node()->add_children_nodes();
  InitNode(card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 12,
           gfx::Rect(60, 60, 180, 140), /*z_order=*/3);
  card->mutable_content_attributes()->set_label("Behind card");

  // Larger modal container at higher z_order beats the smaller card behind it.
  ContentNode* modal = page.mutable_root_node()->add_children_nodes();
  InitNode(modal, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 30,
           gfx::Rect(40, 40, 260, 200), /*z_order=*/10);
  modal->mutable_content_attributes()->set_label("Confirm modal");

  const gfx::RectF area_dip(35, 35, 80, 60);
  std::optional<base::DictValue> hit =
      DescribeNodeForArea(page, area_dip, kScaleFactor);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->FindInt("dom_node_id"), 30);
  EXPECT_EQ(hit->FindStr("label"), "Confirm modal");

  // A cross-origin iframe at an even higher z_order covering the area occludes
  // same-origin nodes behind it.
  ContentNode* xorigin = page.mutable_root_node()->add_children_nodes();
  InitNode(xorigin, optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME, 40,
           gfx::Rect(40, 40, 300, 220), /*z_order=*/20);
  *xorigin->mutable_content_attributes()
       ->mutable_iframe_data()
       ->mutable_frame_data()
       ->mutable_security_origin() =
      Serialize(url::Origin::Create(GURL("https://other.test")));
  EXPECT_FALSE(DescribeNodeForArea(page, area_dip, kScaleFactor));
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaResolvesClickableCardThroughFindControlOrSelf) {
  AnnotatedPageContent page = MakePage();
  ContentNode* link = page.mutable_root_node()->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 40,
           gfx::Rect(60, 60, 200, 160), /*z_order=*/2);
  ContentNode* inner_div = link->add_children_nodes();
  InitNode(inner_div, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
           41, gfx::Rect(60, 60, 200, 160), /*z_order=*/3);
  inner_div->add_children_nodes()
      ->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Clickable card");

  std::optional<base::DictValue> hit =
      DescribeNodeForArea(page, gfx::RectF(35, 35, 90, 70), kScaleFactor);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->FindInt("dom_node_id"), 40);
  EXPECT_EQ(hit->FindStr("type"), "anchor");
  EXPECT_EQ(hit->FindStr("text"), "Clickable card");
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaKeepsEnclosingCardInsteadOfInnerButton) {
  AnnotatedPageContent page = MakePage();
  ContentNode* card = page.mutable_root_node()->add_children_nodes();
  InitNode(card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 10,
           gfx::Rect(60, 60, 240, 180), /*z_order=*/2);
  card->mutable_content_attributes()->set_label("Summary card");
  ContentNode* inner_button = card->add_children_nodes();
  InitNode(inner_button,
           optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL, 11,
           gfx::Rect(160, 130, 40, 40), /*z_order=*/5);

  std::optional<base::DictValue> hit =
      DescribeNodeForArea(page, gfx::RectF(40, 40, 100, 70), kScaleFactor);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->FindInt("dom_node_id"), 10);
  EXPECT_EQ(hit->FindStr("type"), "container");
  EXPECT_EQ(hit->FindStr("label"), "Summary card");
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaHandlesPopupOpenerMalformedIframeAndBadScale) {
  AnnotatedPageContent page = MakePage();
  const gfx::RectF area_dip(35, 35, 80, 60);
  EXPECT_FALSE(DescribeNodeForArea(page, area_dip,
                                   std::numeric_limits<float>::quiet_NaN()));
  EXPECT_FALSE(DescribeNodeForArea(page, area_dip,
                                   std::numeric_limits<float>::infinity()));

  // Empty opener_document_id must not match an empty main document id.
  page.mutable_main_frame_data()->clear_document_identifier();
  auto* popup = page.mutable_popup_window();
  InitNode(popup->mutable_root_node(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT, 1,
           gfx::Rect(0, 0, 400, 400), /*z_order=*/1);
  ContentNode* popup_item = popup->mutable_root_node()->add_children_nodes();
  InitNode(popup_item, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
           77, gfx::Rect(60, 60, 180, 140), /*z_order=*/2);
  popup_item->mutable_content_attributes()->set_label("Popup menu");
  EXPECT_FALSE(DescribeNodeForArea(page, area_dip, kScaleFactor));

  // Same-origin iframe missing document_identifier must not recurse using the
  // parent document's id.
  AnnotatedPageContent iframe_page = MakePage();
  ContentNode* iframe =
      AddIframeWithLink(iframe_page.mutable_root_node(), PageOrigin());
  iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->clear_document_identifier();
  EXPECT_FALSE(DescribeNodeForArea(iframe_page, gfx::RectF(60, 60, 50, 20),
                                   kScaleFactor));
}

TEST(PointerHitTestTest, DescribeNodeForAreaRespectsWrappedLinkFragments) {
  AnnotatedPageContent page = MakePage();
  // Paragraph spanning 2 lines (40 device px each): plain text on line 1, and
  // a link that wraps from line 1 onto line 2 at higher z_order=6.
  ContentNode* paragraph = page.mutable_root_node()->add_children_nodes();
  InitNode(paragraph, optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
           10, gfx::Rect(0, 0, 400, 80), /*z_order=*/5);
  ContentNode* plain_text = paragraph->add_children_nodes();
  InitNode(plain_text, optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT, 11,
           gfx::Rect(0, 0, 300, 40), /*z_order=*/2);
  plain_text->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Plain intro");
  ContentNode* link = paragraph->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 20,
           gfx::Rect(0, 0, 400, 80), /*z_order=*/6);
  AddFragment(link, gfx::Rect(300, 0, 100, 40));
  AddFragment(link, gfx::Rect(0, 40, 120, 40));

  // Scrubbing over plain text on line 1 (covered by link's bounding box, but
  // outside link's fragment boxes) must not match the wrapped link.
  std::optional<base::DictValue> plain_hit =
      DescribeNodeForArea(page, gfx::RectF(10, 0, 80, 20), kScaleFactor);
  ASSERT_TRUE(plain_hit);
  EXPECT_NE(plain_hit->FindInt("dom_node_id"), 20);
  EXPECT_EQ(plain_hit->FindInt("dom_node_id"), 10);

  // Scrubbing over either fragment of the wrapped link matches the link.
  for (const gfx::RectF& link_area :
       {gfx::RectF(150, 0, 50, 20), gfx::RectF(0, 20, 60, 20)}) {
    std::optional<base::DictValue> link_hit =
        DescribeNodeForArea(page, link_area, kScaleFactor);
    ASSERT_TRUE(link_hit);
    EXPECT_EQ(link_hit->FindInt("dom_node_id"), 20);
  }
}

TEST(PointerHitTestTest,
     DescribeNodeForAreaHandlesPopupOcclusionAndMainDocPopup) {
  AnnotatedPageContent page = MakePage();
  ContentNode* behind_card = page.mutable_root_node()->add_children_nodes();
  InitNode(behind_card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
           12, gfx::Rect(80, 80, 240, 240), /*z_order=*/2);
  behind_card->mutable_content_attributes()->set_label("Behind card");

  ContentNode* side_card = page.mutable_root_node()->add_children_nodes();
  InitNode(side_card, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
           15, gfx::Rect(420, 80, 160, 120), /*z_order=*/2);
  side_card->mutable_content_attributes()->set_label("Side card");

  auto* popup = page.mutable_popup_window();
  popup->mutable_opener_document_id()->set_serialized_token("main-document");
  InitNode(popup->mutable_root_node(),
           optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT, 1,
           gfx::Rect(100, 100, 200, 200), /*z_order=*/1);
  ContentNode* option = popup->mutable_root_node()->add_children_nodes();
  InitNode(option, optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER, 77,
           gfx::Rect(100, 100, 200, 80), /*z_order=*/2);
  option->mutable_content_attributes()->set_label("Popup option");

  // Main-document popup node covering the area wins over the card behind it.
  std::optional<base::DictValue> popup_hit =
      DescribeNodeForArea(page, gfx::RectF(55, 55, 80, 30), kScaleFactor);
  ASSERT_TRUE(popup_hit);
  EXPECT_EQ(popup_hit->FindInt("dom_node_id"), 77);
  EXPECT_EQ(popup_hit->FindStr("label"), "Popup option");

  // Area inside the popup where no option covers >= 70% must bail out instead
  // of falling through to the obscured card behind the popup.
  EXPECT_FALSE(
      DescribeNodeForArea(page, gfx::RectF(55, 105, 80, 40), kScaleFactor));

  // Subframe-opened popup overlapping the area also blocks falling through to
  // the obscured main-document card behind it.
  popup->mutable_opener_document_id()->set_serialized_token("iframe-document");
  EXPECT_FALSE(
      DescribeNodeForArea(page, gfx::RectF(55, 55, 80, 30), kScaleFactor));

  // Area completely outside the popup still hits unobstructed main-doc nodes.
  std::optional<base::DictValue> side_hit =
      DescribeNodeForArea(page, gfx::RectF(215, 45, 70, 50), kScaleFactor);
  ASSERT_TRUE(side_hit);
  EXPECT_EQ(side_hit->FindInt("dom_node_id"), 15);
}

TEST(PointerHitTestTest, DescribeNodeForAreaHandlesOverlappingFragments) {
  AnnotatedPageContent page = MakePage();
  ContentNode* link = page.mutable_root_node()->add_children_nodes();
  InitNode(link, optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR, 20,
           gfx::Rect(0, 0, 100, 100), /*z_order=*/5);
  // Two overlapping fragments whose intersection areas sum to 11,000 px^2
  // (6,000 + 5,000) within a 100x100 px area, while their union is 6,000 px^2.
  AddFragment(link, gfx::Rect(0, 0, 60, 100));
  AddFragment(link, gfx::Rect(10, 0, 50, 100));

  // Naive summation would see 110% >= 70%, but union coverage is only 60%.
  EXPECT_FALSE(
      DescribeNodeForArea(page, gfx::RectF(0, 0, 50, 50), kScaleFactor));

  // When true union coverage exceeds 70% (6,000 / 8,000 = 75%), the node hits.
  std::optional<base::DictValue> hit =
      DescribeNodeForArea(page, gfx::RectF(0, 0, 40, 50), kScaleFactor);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->FindInt("dom_node_id"), 20);
}

}  // namespace
}  // namespace actor
