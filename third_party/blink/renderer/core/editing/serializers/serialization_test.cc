// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/serializers/serialization.h"

#include <optional>
#include <string>

#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/editing/position.h"
#include "third_party/blink/renderer/core/editing/serializers/markup_accumulator.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_context.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/math_transform.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

// See third_party/googletest/src/googletest/docs/advanced.md for supported
// regexp operators.
using ::testing::MatchesRegex;

class SerializationTest : public EditingTestBase {
 protected:
  std::string SerializeToHtmlText(const Node& node) {
    // We use same |CreateMarkupOptions| used in
    // |FrameSelection::SelectedHTMLForClipboard()|
    return CreateMarkup(Position::BeforeNode(node), Position::AfterNode(node),
                        CreateMarkupOptions::Builder()
                            .SetShouldAnnotateForInterchange(true)
                            .SetShouldResolveUrls(ResolveUrls::kNonLocal)
                            .Build())
        .Utf8();
  }

  String AsciiToItalicMathVariant(char ascii) {
    UChar32 math_char = blink::unicode::ItalicMathVariant(ascii);
    StringBuilder builder;
    builder.Append(math_char);
    return builder.ReleaseString();
  }

  String StrictlyProcessedMarkup(const String& html) {
    return CreateStrictlyProcessedMarkupWithContext(GetDocument(), html, 0,
                                                    html.length(), KURL());
  }

  Element* GetFirstChildElementNamed(const Node& parent,
                                     const AtomicString& tag_name) {
    for (Node* child = parent.firstChild(); child;
         child = child->nextSibling()) {
      if (auto* element = DynamicTo<Element>(child)) {
        if (element->nodeName() == tag_name) {
          return element;
        }
      }
    }
    return nullptr;
  }
};

// Regression test for https://crbug.com/1032673
TEST_F(SerializationTest, CantCreateFragmentCrash) {
  // CreateFragmentFromMarkupWithContext() fails to create a fragment for the
  // following markup. Should return nullptr as the strictly processed fragment
  // instead of crashing.
  const String html =
      "<article><dcell></dcell>A<td><dcol></"
      "dcol>A0<td>&percnt;&lbrack;<command></"
      "command><img>0AA00A0AAAAAAA00A<optgroup>&NotLess;&Eacute;&andand;&"
      "Uarrocir;&jfr;&esim;&Alpha;&angmsdab;&ogt;&lesseqqgtr;&vBar;&plankv;&"
      "curlywedge;&lcedil;&Mfr;&Barwed;&rlm;<kbd><animateColor></"
      "animateColor>A000AA0AA000A0<plaintext></"
      "plaintext><title>0A0AA00A0A0AA000A<switch><img "
      "src=\"../resources/abe.png\"> zz";
  DocumentFragment* strictly_processed_fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), html, 0, html.length(), KURL());
  EXPECT_FALSE(strictly_processed_fragment);
}

// Regression test for https://crbug.com/1310535
TEST_F(SerializationTest, CreateFragmentWithDataUrlCrash) {
  // When same data: URL is set for filter and style image with a style element
  // CreateStrictlyProcessedFragmentFromMarkupWithContext() triggers
  // ResourceLoader::Start(), and EmptyLocalFrameClientWithFailingLoaderFactory
  // ::CreateURLLoaderFactory() will be called.
  // Note: Ideally ResourceLoader::Start() don't need to call
  // EmptyLocalFrameClientWithFailingLoaderFactory::CreateURLLoaderFactory() for
  // data: URL.
  const String html =
      "<div style=\"filter: url(data:image/gif;base64,xx);\">"
      "<style>body {background: url(data:image/gif;base64,xx);}</style>";
  DocumentFragment* strictly_processed_fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), html, 0, html.length(), KURL());
  EXPECT_TRUE(strictly_processed_fragment);
}

// Regression test for https://crbug.com/464761431
// A test to confirm that a crash does not occur even if an external URL
// request is requested during serialization.
TEST_F(SerializationTest, CreateFragmentWithDataExternalUrlCrash) {
  const String html =
      "<link rel=\"stylesheet\" href=\"https://example.com/1\">"
      "<style></style>";
  DocumentFragment* strictly_processed_fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), html, 0, html.length(), KURL());
  EXPECT_TRUE(strictly_processed_fragment);
}

// Regression test for https://crbug.com/464761431
// A test to confirm that SingleRequestURLLoaderFactory returned by
// EmptyLocalFrameClientWithFailingLoaderFactory is not used multiple times by
// mistake.
TEST_F(SerializationTest, CreateFragmentWithDataExternalUrlsCrash) {
  const String html =
      "<link rel=\"stylesheet\" href=\"https://example.com/1\">"
      "<link rel=\"stylesheet\" href=\"https://example.com/2\">"
      "<style></style>";
  DocumentFragment* strictly_processed_fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), html, 0, html.length(), KURL());
  EXPECT_TRUE(strictly_processed_fragment);
}

// http://crbug.com/938590
TEST_F(SerializationTest, Link) {
  InsertStyleElement(
      "a { color: #010101; }"
      "a:link { color: #020202; }"
      "a:visited { color: #030303; }");
  SetBodyContent(
      "<a id=a1>text</a>"
      "<a id=a2 href=''>visited</a>"
      "<a id=a3 href='https://1.1.1.1/'>unvisited</a>");

  const auto& a1 = *GetElementById("a1");
  const auto& style1 = a1.ComputedStyleRef();
  const auto& a2 = *GetElementById("a2");
  const auto& style2 = a2.ComputedStyleRef();
  const auto& a3 = *GetElementById("a3");
  const auto& style3 = a3.ComputedStyleRef();

  // a1
  ASSERT_THAT(style1.InsideLink(), EInsideLink::kNotInsideLink);
  ASSERT_THAT(style1.VisitedDependentColor(GetCSSPropertyColor()),
              Color::FromRGB(1, 1, 1))
      << "should not be :visited/:link color";
  EXPECT_THAT(
      SerializeToHtmlText(a1),
      MatchesRegex(
          R"re(<a id="a1" style=".*;? ?color: rgb\(1, 1, 1\);.*">text</a>)re"));

  // a2
  // Note: Because href="" means current document URI, it is visited.
  // We should have :link color instead of :visited color not to expose
  // visited/unvisited state of link for privacy reason.
  ASSERT_THAT(style2.InsideLink(), EInsideLink::kInsideVisitedLink);
  ASSERT_THAT(style2.VisitedDependentColor(GetCSSPropertyColor()),
              Color::FromRGB(3, 3, 3))
      << "should be :visited color";
  EXPECT_THAT(
      SerializeToHtmlText(a2),
      MatchesRegex(
          R"re(<a id="a2" href="" style=".*;? ?color: rgb\(2, 2, 2\);.*">visited</a>)re"));

  // a3
  ASSERT_THAT(style3.InsideLink(), EInsideLink::kInsideUnvisitedLink);
  ASSERT_THAT(style3.VisitedDependentColor(GetCSSPropertyColor()),
              Color::FromRGB(2, 2, 2))
      << "should be :link color";
  EXPECT_THAT(
      SerializeToHtmlText(a3),
      MatchesRegex(
          R"re(<a id="a3" href="https://1.1.1.1/" style=".*;? ?color: rgb\(2, 2, 2\);.*">unvisited</a>)re"));
}

// Regression test for https://crbug.com/1032389
TEST_F(SerializationTest, SVGForeignObjectCrash) {
  const String markup =
      "<svg>"
      "  <foreignObject>"
      "    <br>"
      "    <div style=\"height: 50px;\"></div>"
      "  </foreignObject>"
      "</svg>"
      "<span>\u00A0</span>";
  DocumentFragment* strictly_processed_fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), markup, 0, markup.length(), KURL());
  // This is a crash test. We don't verify the content of the strictly processed
  // markup as it's too verbose and not interesting.
  EXPECT_TRUE(strictly_processed_fragment);
}

TEST_F(SerializationTest, StrictlyProcessedMarkupDropsScriptsAndPlugins) {
  const String markup =
      "<div>safe"
      "<script>alert(1)</script>"
      "<svg><script>alert(2)</script><circle></circle></svg>"
      "<object data='plugin'></object>"
      "<embed src='plugin'>"
      "<applet code='plugin'></applet>"
      "</div>";

  EXPECT_EQ("<div>safe<svg><circle></circle></svg></div>",
            StrictlyProcessedMarkup(markup));
}

class SerializationUnsafeHeadTagTest
    : public SerializationTest,
      public testing::WithParamInterface<std::string> {};

// Without stylesheets, remove unsafe tags in ordinary DOM and template contents
// while preserving other markup, including hidden content and relative URLs.
TEST_P(SerializationUnsafeHeadTagTest,
       StrictlyProcessedMarkupDropsUnsafeHeadTagsAndPreservesOtherMarkup) {
  const String tag_markup = String(GetParam());
  const String safe_markup =
      "<span style=\"display: none\">hidden</span>"
      "<a href=\"relative\">safe</a>";
  // Repeat the same tag to check that removal doesn't skip adjacent siblings,
  // nested tags, or tags after preserved content and after the container.
  const String markup = tag_markup + tag_markup + "<div>" + tag_markup +
                        safe_markup + tag_markup + "</div>" + tag_markup;

  EXPECT_EQ("<div>" + safe_markup + "</div>", StrictlyProcessedMarkup(markup));

  const String template_markup = "<template>" + tag_markup + "<template>" +
                                 tag_markup + safe_markup + "</template>" +
                                 tag_markup + safe_markup + "</template>";
  const String expected_template_markup = "<template><template>" + safe_markup +
                                          "</template>" + safe_markup +
                                          "</template>";
  EXPECT_EQ(expected_template_markup + "<div>safe</div>",
            StrictlyProcessedMarkup(template_markup + tag_markup +
                                    "<div>safe</div>"));
}

// Inline display overrides must not allow an unsafe tag to survive or force
// heavyweight serialization of the remaining content.
TEST_P(SerializationUnsafeHeadTagTest,
       StrictlyProcessedMarkupDropsUnsafeHeadTagWithInlineStyle) {
  const String tag_markup = String(GetParam());
  const String markup = tag_markup.substr(0, tag_markup.length() - 1) +
                        " style='display: block'><div>safe</div>";

  EXPECT_EQ("<div>safe</div>", StrictlyProcessedMarkup(markup));
}

// With a stylesheet forcing heavyweight serialization, remove the unsafe tag
// despite its display override while still converting legitimate styles inline.
TEST_P(SerializationUnsafeHeadTagTest,
       StrictlyProcessedMarkupDropsUnsafeHeadTagWithStylesheet) {
  const String style =
      "<style>base, link, meta { display: block; }"
      "div { color: rgb(1, 2, 3); }</style>";
  const String tag_markup = String(GetParam());
  const String safe_markup = "<div>safe</div>";
  const String sanitized_markup =
      StrictlyProcessedMarkup(style + tag_markup + safe_markup);

  EXPECT_EQ(StrictlyProcessedMarkup(style + safe_markup), sanitized_markup);
  EXPECT_NE(kNotFound, sanitized_markup.find("safe")) << sanitized_markup;
  EXPECT_NE(kNotFound, sanitized_markup.find("color: rgb(1, 2, 3)"))
      << sanitized_markup;
}

INSTANTIATE_TEST_SUITE_P(
    UnsafeHeadTags,
    SerializationUnsafeHeadTagTest,
    testing::Values(
        "<base href='https://attacker.example/'>",
        "<link rel='stylesheet' href='https://attacker.example/style.css'>",
        "<meta http-equiv='refresh' "
        "content='0; url=https://attacker.example/'>"));

TEST_F(SerializationTest, StrictlyProcessedMarkupStripsScriptingAttributes) {
  const String markup =
      "<a href='javascript:alert(1)' onclick='alert(2)' title='safe'>link</a>"
      "<img src='x' onerror='alert(3)'>"
      "<iframe srcdoc='<script>alert(4)</script>'></iframe>"
      "<svg><a href='javascript:alert(5)'><text onclick='alert(6)'>x</text>"
      "</a></svg>";

  EXPECT_EQ(
      "<a title=\"safe\">link</a><img src=\"x\"><iframe></iframe>"
      "<svg><a><text>x</text></a></svg>",
      StrictlyProcessedMarkup(markup));
}

TEST_F(SerializationTest,
       StrictlyProcessedFragmentDoesNotResolveToJavaScriptURL) {
  const String base_url = "javascript:alert(1)//";
  const String markup =
      "<a href='#x'>link</a>"
      "<img src='image.png'>";

  DocumentFragment* fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), markup, 0, markup.length(), base_url);
  ASSERT_TRUE(fragment);
  const auto* anchor = To<Element>(fragment->firstChild());
  ASSERT_TRUE(anchor);
  EXPECT_FALSE(
      ProtocolIsJavaScript(anchor->getAttribute(html_names::kHrefAttr)));
  const auto* image = To<Element>(anchor->nextSibling());
  ASSERT_TRUE(image);
  EXPECT_FALSE(ProtocolIsJavaScript(image->getAttribute(html_names::kSrcAttr)));

  const String final_markup = CreateStrictlyProcessedMarkupWithContext(
      GetDocument(), markup, 0, markup.length(), base_url, kIncludeNode,
      ResolveUrls::kAll);
  EXPECT_EQ(kNotFound, final_markup.find("javascript:")) << final_markup;
}

// Regression test for https://crbug.com/578083806
TEST_F(SerializationTest,
       StrictlyProcessedMarkupStripsNestedSvgUseNonLocalHrefs) {
  const String select_markup =
      "<select><svg><use href='#safe'>"
      "<use href='https://example.com/external.svg#payload'></use>"
      "<use href='http://example.com/external.svg#payload'></use>"
      "<use xlink:href='https://example.com/external.svg#payload'></use>"
      "<use href='data:image/svg+xml,<svg id=\"x\"></svg>#x'></use>"
      "<use href='#also-safe'></use>"
      "</use></svg></select>";
  const String sanitized_select = StrictlyProcessedMarkup(select_markup);
  EXPECT_EQ(kNotFound, sanitized_select.find("external.svg"))
      << sanitized_select;
  EXPECT_EQ(kNotFound, sanitized_select.find("data:")) << sanitized_select;
  EXPECT_NE(kNotFound, sanitized_select.find("href=\"#safe\""))
      << sanitized_select;
  EXPECT_NE(kNotFound, sanitized_select.find("href=\"#also-safe\""))
      << sanitized_select;

  const String plain_nested_markup =
      "<svg><use href='#safe'>"
      "<use href='https://example.com/external.svg#payload'></use>"
      "</use></svg>";
  const String sanitized_plain_nested =
      StrictlyProcessedMarkup(plain_nested_markup);
  EXPECT_EQ(kNotFound, sanitized_plain_nested.find("external.svg"))
      << sanitized_plain_nested;
  EXPECT_NE(kNotFound, sanitized_plain_nested.find("href=\"#safe\""))
      << sanitized_plain_nested;

  const String display_contents_markup =
      "<svg><use href='#safe' style='display: contents'>"
      "<use href='https://example.com/external.svg#payload' "
      "style='display: contents'></use>"
      "</use></svg>";
  const String sanitized_display_contents =
      StrictlyProcessedMarkup(display_contents_markup);
  EXPECT_EQ(kNotFound, sanitized_display_contents.find("external.svg"))
      << sanitized_display_contents;
  EXPECT_NE(kNotFound, sanitized_display_contents.find("href=\"#safe\""))
      << sanitized_display_contents;

  const String deep_with_style_markup =
      "<style>div { color: rgb(1, 2, 3); }</style>"
      "<select><svg><use href='#safe1'><g><use href='#safe2'>"
      "<use href='https://example.com/external.svg#payload'></use>"
      "</use></g></use></svg></select>"
      "<div>safe</div>";
  const String sanitized_deep = StrictlyProcessedMarkup(deep_with_style_markup);
  EXPECT_EQ(kNotFound, sanitized_deep.find("external.svg")) << sanitized_deep;
  EXPECT_NE(kNotFound, sanitized_deep.find("href=\"#safe1\""))
      << sanitized_deep;
  EXPECT_NE(kNotFound, sanitized_deep.find("href=\"#safe2\""))
      << sanitized_deep;
  EXPECT_NE(kNotFound, sanitized_deep.find("color: rgb(1, 2, 3)"))
      << sanitized_deep;

  // Keeping only local <use> elements should not force heavyweight style
  // sanitization.
  const String local_only_markup =
      "<div><span style=\"display: none\">hidden</span>"
      "<svg><defs><rect id=\"r\" width=\"10\" height=\"10\"></rect></defs>"
      "<use href=\"#r\"><use href=\"#r\"></use></use></svg></div>";
  EXPECT_EQ(local_only_markup, StrictlyProcessedMarkup(local_only_markup));
}

// Regression test for https://crbug.com/40840595
TEST_F(SerializationTest, CSSFontFaceLoadCrash) {
  const String markup =
      "<style>"
      "  @font-face {"
      "    font-family: \"custom-font\";"
      "    src: "
      "url(\"https://mdn.github.io/css-examples/web-fonts/VeraSeBd.ttf\");"
      "  }"
      "  </style>"
      "<span style=\"font-family: custom-font\">lorem ipsum</span>";
  const String sanitized_markup = CreateStrictlyProcessedMarkupWithContext(
      GetDocument(), markup, 0, markup.length(), KURL());
  // This is a crash test. We don't verify the content of the strictly processed
  // markup as it is not interesting.
  EXPECT_TRUE(sanitized_markup);
}

// Tests that the entire <math> element is serialized and deserialized with
// proper structure and namespace.
TEST_F(SerializationTest, MathML_EntireMathElement) {
  SetBodyContent(
      "<math xmlns='http://www.w3.org/1998/Math/MathML'>"
      "<mrow><mi>x</mi><mo>+</mo><mi>y</mi></mrow>"
      "</math>");
  const auto& original_math_element = *GetDocument().body()->firstChild();
  std::string serialized_markup = SerializeToHtmlText(original_math_element);

  SetBodyContent(serialized_markup);

  const auto& math_root = *GetDocument().body()->firstChild();
  EXPECT_EQ(math_root.nodeName(), "math");
  EXPECT_TRUE(To<Element>(math_root).hasAttribute(AtomicString("xmlns")));
  EXPECT_EQ(To<Element>(math_root).getAttribute(AtomicString("xmlns")),
            mathml_names::kNamespaceURI);

  const auto* math_row =
      GetFirstChildElementNamed(math_root, AtomicString("mrow"));
  ASSERT_NE(math_row, nullptr) << "mrow element not found";
  EXPECT_EQ(math_row->parentNode(), &math_root);

  int mi_count = 0;
  bool found_mo = false;
  String mo_content;

  for (Node* child = math_row->firstChild(); child;
       child = child->nextSibling()) {
    const auto& name = child->nodeName();
    if (name == "mi") {
      ++mi_count;
    } else if (name == "mo") {
      found_mo = true;
      mo_content = child->textContent().SimplifyWhiteSpace();
    }
  }

  EXPECT_EQ(mi_count, 2);
  EXPECT_TRUE(found_mo);
  EXPECT_EQ(mo_content, "+");
}

// Tests that partial selection inside <math> preserves ancestor structure and
// serializes math italic characters.
TEST_F(SerializationTest, MathML_PartialSelectionInsideMath) {
  SetBodyContent(
      "<math xmlns='http://www.w3.org/1998/Math/MathML'>"
      "<mrow><mi>x</mi><mo>+</mo><mi>y</mi></mrow>"
      "<mrow><mi>a</mi><mo>+</mo><mi>b</mi></mrow>"
      "</math>");
  const auto& mrow = *GetDocument().body()->firstChild()->firstChild();
  const auto& mo = *mrow.firstChild()->nextSibling();
  const auto& mi_y = *mrow.lastChild();

  std::string serialized_markup =
      CreateMarkup(Position::BeforeNode(mo), Position::AfterNode(mi_y),
                   CreateMarkupOptions::Builder()
                       .SetShouldAnnotateForInterchange(true)
                       .Build())
          .Utf8();

  SetBodyContent(serialized_markup);

  const auto& math_root = *GetDocument().body()->firstChild();
  EXPECT_EQ(math_root.nodeName(), "math");
  EXPECT_TRUE(To<Element>(math_root).hasAttribute(AtomicString("xmlns")));
  EXPECT_EQ(To<Element>(math_root).getAttribute(AtomicString("xmlns")),
            mathml_names::kNamespaceURI);

  const auto* math_row =
      GetFirstChildElementNamed(math_root, AtomicString("mrow"));
  ASSERT_NE(math_row, nullptr) << "mrow element not found";

  // Verify that serialized markup contains only one mrow (from partial
  // selection)
  int mrow_count = 0;
  for (Node* child = math_root.firstChild(); child;
       child = child->nextSibling()) {
    if (child->nodeName() == "mrow") {
      ++mrow_count;
    }
  }
  EXPECT_EQ(mrow_count, 1)
      << "Should have exactly one mrow from partial selection";

  bool found_mo = false;
  bool found_mi = false;
  String mo_content, mi_content;

  for (Node* child = math_row->firstChild(); child;
       child = child->nextSibling()) {
    const auto& name = child->nodeName();
    if (name == "mo") {
      found_mo = true;
      mo_content = child->textContent().SimplifyWhiteSpace();
    } else if (name == "mi") {
      found_mi = true;
      mi_content = child->textContent().SimplifyWhiteSpace();
    }
  }

  EXPECT_TRUE(found_mo);
  EXPECT_EQ(mo_content, "+");
  EXPECT_TRUE(found_mi);
  EXPECT_EQ(mi_content, AsciiToItalicMathVariant('y'));
}

// Tests that <mfrac> with nested <msup> and <msub> elements preserves correct
// structure and semantic characters.
TEST_F(SerializationTest, MathML_FractionWithSuperscript) {
  SetBodyContent(
      "<math xmlns='http://www.w3.org/1998/Math/MathML'>"
      "<mfrac>"
      "<msup><mi>x</mi><mn>2</mn></msup>"
      "<msub><mi>y</mi><mn>1</mn></msub>"
      "</mfrac>"
      "</math>");
  const auto& math_root = *GetDocument().body()->firstChild();
  std::string serialized_markup = SerializeToHtmlText(math_root);
  SetBodyContent(serialized_markup);

  const auto& parsed_math = *GetDocument().body()->firstChild();
  EXPECT_EQ(parsed_math.nodeName(), "math");

  const auto* math_fraction =
      GetFirstChildElementNamed(parsed_math, AtomicString("mfrac"));
  ASSERT_NE(math_fraction, nullptr) << "mfrac element not found";
  EXPECT_EQ(math_fraction->parentNode(), &parsed_math);

  Node* first_child = math_fraction->firstChild();
  Node* second_child = first_child ? first_child->nextSibling() : nullptr;

  ASSERT_TRUE(first_child && second_child);
  EXPECT_EQ(first_child->nodeName(), "msup");
  EXPECT_EQ(second_child->nodeName(), "msub");

  Node* msup_first = first_child->firstChild();
  Node* msup_second = msup_first ? msup_first->nextSibling() : nullptr;

  ASSERT_TRUE(msup_first && msup_second);
  EXPECT_EQ(msup_first->nodeName(), "mi");
  EXPECT_EQ(msup_second->nodeName(), "mn");
  EXPECT_EQ(msup_first->textContent().SimplifyWhiteSpace(),
            AsciiToItalicMathVariant('x'));
  EXPECT_EQ(msup_second->textContent().SimplifyWhiteSpace(), "2");

  Node* msub_first = second_child->firstChild();
  Node* msub_second = msub_first ? msub_first->nextSibling() : nullptr;

  ASSERT_TRUE(msub_first && msub_second);
  EXPECT_EQ(msub_first->nodeName(), "mi");
  EXPECT_EQ(msub_second->nodeName(), "mn");
  EXPECT_EQ(msub_first->textContent().SimplifyWhiteSpace(),
            AsciiToItalicMathVariant('y'));
  EXPECT_EQ(msub_second->textContent().SimplifyWhiteSpace(), "1");
}

// Tests that selection of <mtr> in a MathML table preserves full ancestor
// hierarchy and cell content.
TEST_F(SerializationTest, MathML_TableWithTextElements) {
  SetBodyContent(
      "<math xmlns='http://www.w3.org/1998/Math/MathML'>"
      "<mtable>"
      "<mtr>"
      "<mtd><mtext>sin</mtext></mtd>"
      "<mtd><ms>result</ms></mtd>"
      "</mtr>"
      "</mtable>"
      "</math>");
  const auto& mtable = *GetDocument().body()->firstChild()->firstChild();
  const auto& row = *mtable.firstChild();

  std::string serialized_markup =
      CreateMarkup(Position::BeforeNode(row), Position::AfterNode(row),
                   CreateMarkupOptions::Builder()
                       .SetShouldAnnotateForInterchange(true)
                       .Build())
          .Utf8();

  SetBodyContent(serialized_markup);

  const auto& math_root = *GetDocument().body()->firstChild();
  EXPECT_EQ(math_root.nodeName(), "math");

  const auto* math_table =
      GetFirstChildElementNamed(math_root, AtomicString("mtable"));
  ASSERT_NE(math_table, nullptr) << "mtable element not found";
  EXPECT_EQ(math_table->parentNode(), &math_root);

  const auto* table_row =
      GetFirstChildElementNamed(*math_table, AtomicString("mtr"));
  ASSERT_NE(table_row, nullptr) << "mtr element not found";
  EXPECT_EQ(table_row->parentNode(), math_table);

  Node* first_cell = table_row->firstChild();
  Node* second_cell = first_cell ? first_cell->nextSibling() : nullptr;

  ASSERT_TRUE(first_cell && second_cell);
  EXPECT_EQ(first_cell->nodeName(), "mtd");
  EXPECT_EQ(second_cell->nodeName(), "mtd");

  Node* mtext_element = first_cell->firstChild();
  ASSERT_TRUE(mtext_element);
  EXPECT_EQ(mtext_element->nodeName(), "mtext");
  EXPECT_EQ(mtext_element->textContent().SimplifyWhiteSpace(), "sin");

  Node* ms_element = second_cell->firstChild();
  ASSERT_TRUE(ms_element);
  EXPECT_EQ(ms_element->nodeName(), "ms");
  EXPECT_EQ(ms_element->textContent().SimplifyWhiteSpace(), "result");
}

TEST_F(SerializationTest, ReplaceChildrenWithFragment) {
  for (bool feature_enabled : {true, false}) {
    ScopedReplaceChildrenWithFragmentFastPathForTest scoped_feature(
        feature_enabled);

    // Replace children of an empty container with a non-empty fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      ASSERT_FALSE(container->hasChildren());

      auto* fragment = DocumentFragment::Create(GetDocument());
      Element* child1 = GetDocument().CreateRawElement(html_names::kSpanTag);
      Element* child2 = GetDocument().CreateRawElement(html_names::kPTag);
      fragment->AppendChild(child1);
      fragment->AppendChild(child2);

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_TRUE(container->hasChildren());
      EXPECT_EQ(container->firstChild(), child1);
      EXPECT_EQ(container->lastChild(), child2);
      EXPECT_EQ(container->firstChild()->nextSibling(), child2);
    }

    // Replace children of an empty container with an empty fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      ASSERT_FALSE(container->hasChildren());
      auto* empty_fragment = DocumentFragment::Create(GetDocument());

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, empty_fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_FALSE(container->hasChildren());
    }

    // Replace children of a container with a single child (HasOneChild)
    // with a non-empty fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      ASSERT_TRUE(container->HasOneChild());

      auto* fragment = DocumentFragment::Create(GetDocument());
      Element* child = GetDocument().CreateRawElement(html_names::kPTag);
      fragment->AppendChild(child);

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_TRUE(container->hasChildren());
      EXPECT_EQ(container->firstChild(), child);
    }

    // Replace children of a container with a single child with an empty
    // fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      ASSERT_TRUE(container->HasOneChild());

      auto* empty_fragment = DocumentFragment::Create(GetDocument());

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, empty_fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_FALSE(container->hasChildren());
    }

    // Replace children of a container with multiple children using a
    // non-empty fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      ASSERT_TRUE(container->hasChildren());

      auto* fragment = DocumentFragment::Create(GetDocument());
      Element* child = GetDocument().CreateRawElement(html_names::kPTag);
      fragment->AppendChild(child);

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_TRUE(container->hasChildren());
      EXPECT_EQ(container->firstChild(), child);
      EXPECT_EQ(container->lastChild(), child);
    }

    // Replace children of a container with multiple children using an empty
    // fragment.
    {
      Element* container = GetDocument().CreateRawElement(html_names::kDivTag);
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      container->AppendChild(
          GetDocument().CreateRawElement(html_names::kSpanTag));
      ASSERT_TRUE(container->hasChildren());

      auto* empty_fragment = DocumentFragment::Create(GetDocument());

      DummyExceptionStateForTesting exception_state;
      ReplaceChildrenWithFragment(container, empty_fragment, exception_state);
      EXPECT_FALSE(exception_state.HadException());
      EXPECT_FALSE(container->hasChildren());
    }
  }
}

struct SerializationUrlTestCase {
  const char* value;
  const char* resolved_value;
  bool potentially_dangling_markup;
};

class SerializationUrlTest
    : public SerializationTest,
      public testing::WithParamInterface<SerializationUrlTestCase> {
 protected:
  void SetUp() override {
    SerializationTest::SetUp();
    GetDocument().SetURL(KURL("https://example.com/dir/page.html"));
    SetBodyContent("<img id='image'>");
    Element* image = GetElementById("image");
    image->setAttribute(html_names::kSrcAttr, AtomicString(GetParam().value));
    image->setAttribute(html_names::kTitleAttr, AtomicString(GetParam().value));
    UpdateAllLifecyclePhasesForTest();

    const KURL url = GetDocument().CompleteURL(GetParam().value);
    ASSERT_TRUE(url.IsValid());
    ASSERT_EQ(GetParam().resolved_value, url.GetString());
    ASSERT_EQ(GetParam().potentially_dangling_markup,
              url.PotentiallyDanglingMarkup());
  }

  String ExpectedResolvedValue() const {
    return GetParam().potentially_dangling_markup ? GetParam().value
                                                  : GetParam().resolved_value;
  }

  DocumentFragment* ParseHTMLFragment(const String& markup) {
    auto* fragment = DocumentFragment::Create(GetDocument());
    fragment->ParseHTML(markup, GetDocument().body(), nullptr);
    return fragment;
  }

  void ExpectImageURL(const DocumentFragment& fragment,
                      String expected_value,
                      SerializationType type = SerializationType::kHtml) {
    const auto* image = DynamicTo<Element>(fragment.firstChild());
    ASSERT_TRUE(image);
    String expected_title(GetParam().value);
    if (type == SerializationType::kHtml) {
      // HTML normalizes literal CR to LF; XML preserves CR via a reference.
      expected_value.Replace('\r', '\n');
      expected_title.Replace('\r', '\n');
    }
    EXPECT_EQ(expected_value, image->getAttribute(html_names::kSrcAttr));
    EXPECT_EQ(expected_title, image->getAttribute(html_names::kTitleAttr));

    const KURL url =
        GetDocument().CompleteURL(image->getAttribute(html_names::kSrcAttr));
    EXPECT_EQ(GetParam().potentially_dangling_markup,
              url.PotentiallyDanglingMarkup());
    ResourceRequest request(url);
    request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
    request.SetRequestorOrigin(
        GetDocument().GetExecutionContext()->GetSecurityOrigin());
    const auto blocked_reason = GetDocument().Fetcher()->Context().CanRequest(
        ResourceType::kImage, request, url, ResourceLoaderOptions(nullptr),
        ReportingDisposition::kSuppressReporting, std::nullopt);
    if (GetParam().potentially_dangling_markup) {
      EXPECT_EQ(ResourceRequestBlockedReason::kOther, blocked_reason);
    } else {
      EXPECT_EQ(std::nullopt, blocked_reason);
    }
  }
};

TEST_P(SerializationUrlTest, SerializeURLAttributes) {
  for (SerializationType type :
       {SerializationType::kHtml, SerializationType::kXml}) {
    for (ResolveUrls resolve :
         {ResolveUrls::kNone, ResolveUrls::kAll, ResolveUrls::kNonLocal}) {
      SCOPED_TRACE(testing::Message()
                   << "type=" << static_cast<int>(type)
                   << " resolve=" << static_cast<int>(resolve));
      MarkupAccumulator accumulator(resolve, type, ShadowRootInclusion());
      const String markup = accumulator.SerializeNodes<EditingStrategy>(
          *GetElementById("image"), kIncludeNode);
      DocumentFragment* fragment;
      if (type == SerializationType::kHtml) {
        fragment = ParseHTMLFragment(markup);
      } else {
        fragment = DocumentFragment::Create(GetDocument());
        DummyExceptionStateForTesting exception_state;
        ASSERT_TRUE(
            fragment->ParseXML(markup, GetDocument().body(), exception_state));
        ASSERT_FALSE(exception_state.HadException());
      }
      ASSERT_TRUE(fragment);
      ExpectImageURL(*fragment,
                     resolve == ResolveUrls::kNone ? String(GetParam().value)
                                                   : ExpectedResolvedValue(),
                     type);
    }
  }
}

TEST_P(SerializationUrlTest, SerializeStyledURLAttributes) {
  const String markup(SerializeToHtmlText(*GetElementById("image")));
  DocumentFragment* fragment = ParseHTMLFragment(markup);
  ASSERT_TRUE(fragment);
  ExpectImageURL(*fragment, ExpectedResolvedValue());
}

TEST_P(SerializationUrlTest, StrictlyProcessedFragmentURLAttributes) {
  const String markup = CreateMarkup(GetElementById("image"));
  DocumentFragment* fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), markup, 0, markup.length(),
          "https://example.com/dir/source.html");
  ASSERT_TRUE(fragment);
  ExpectImageURL(*fragment, ExpectedResolvedValue());
}

TEST_P(SerializationUrlTest, StrictlyProcessedMarkupURLAttributes) {
  const String markup = CreateMarkup(GetElementById("image"));
  const String processed_markup = CreateStrictlyProcessedMarkupWithContext(
      GetDocument(), markup, 0, markup.length(),
      "https://example.com/dir/source.html", kIncludeNode, ResolveUrls::kAll);
  ASSERT_FALSE(processed_markup.IsNull());
  DocumentFragment* fragment = ParseHTMLFragment(processed_markup);
  ASSERT_TRUE(fragment);
  ExpectImageURL(*fragment, ExpectedResolvedValue());
}

INSTANTIATE_TEST_SUITE_P(
    URLAttributes,
    SerializationUrlTest,
    testing::Values(
        SerializationUrlTestCase{"image.png",
                                 "https://example.com/dir/image.png", false},
        SerializationUrlTestCase{"image.png?q=a\nb",
                                 "https://example.com/dir/image.png?q=ab",
                                 false},
        SerializationUrlTestCase{
            "image.png?q=<secret",
            "https://example.com/dir/image.png?q=%3Csecret", false},
        SerializationUrlTestCase{
            "image.png?q=%3C\nsecret",
            "https://example.com/dir/image.png?q=%3Csecret", false},
        SerializationUrlTestCase{
            "image.png?q=%0A<secret",
            "https://example.com/dir/image.png?q=%0A%3Csecret", false},
        SerializationUrlTestCase{
            "image.png?q=\n<secret",
            "https://example.com/dir/image.png?q=%3Csecret", true},
        SerializationUrlTestCase{
            "image.png?q=\r<secret",
            "https://example.com/dir/image.png?q=%3Csecret", true},
        SerializationUrlTestCase{
            "image.png?q=\t<secret",
            "https://example.com/dir/image.png?q=%3Csecret", true},
        SerializationUrlTestCase{"https://other.example/image.png?q=\n<secret",
                                 "https://other.example/image.png?q=%3Csecret",
                                 true},
        SerializationUrlTestCase{"https://other.example/image.png?q=\r<secret",
                                 "https://other.example/image.png?q=%3Csecret",
                                 true},
        SerializationUrlTestCase{"https://other.example/image.png?q=\t<secret",
                                 "https://other.example/image.png?q=%3Csecret",
                                 true},
        SerializationUrlTestCase{"//other.example/image.png?q=\n<secret",
                                 "https://other.example/image.png?q=%3Csecret",
                                 true},
        SerializationUrlTestCase{"/image.png?q=\n<secret",
                                 "https://example.com/image.png?q=%3Csecret",
                                 true},
        SerializationUrlTestCase{"image.png#\n<secret",
                                 "https://example.com/dir/image.png#%3Csecret",
                                 true}));

TEST_F(SerializationTest, ResolveNonLocalURLsPreservesFileURLAttributes) {
  GetDocument().SetURL(KURL("file:///dir/page.html"));
  SetBodyContent(
      "<a id='link' href='image.png'>link</a>"
      "<img id='image' src='image.png?q=&#10;&lt;secret'>");
  for (const char* id : {"link", "image"}) {
    const Element* element = GetElementById(id);
    EXPECT_EQ(CreateMarkup(element),
              CreateMarkup(element, kIncludeNode, ResolveUrls::kNonLocal));
  }
  EXPECT_NE(kNotFound, CreateMarkup(GetElementById("link"), kIncludeNode,
                                    ResolveUrls::kAll)
                           .find("href=\"file:///dir/image.png\""));
  EXPECT_EQ(
      CreateMarkup(GetElementById("image")),
      CreateMarkup(GetElementById("image"), kIncludeNode, ResolveUrls::kAll));
}

TEST_F(SerializationTest, CompleteURLsPreservesDanglingBaseURLAttributes) {
  const String base_url = "https://example.com/dir/\n<secret/";
  ASSERT_TRUE(KURL(base_url).PotentiallyDanglingMarkup());
  const String markup =
      "<a href='image.png'>link</a>"
      "<img src='https://other.example/image.png?q=a&#10;b'>";
  DocumentFragment* fragment =
      CreateStrictlyProcessedFragmentFromMarkupWithContext(
          GetDocument(), markup, 0, markup.length(), base_url);
  ASSERT_TRUE(fragment);
  const auto* anchor = DynamicTo<Element>(fragment->firstChild());
  ASSERT_TRUE(anchor);
  EXPECT_EQ("image.png", anchor->getAttribute(html_names::kHrefAttr));
  EXPECT_TRUE(KURL(KURL(base_url), anchor->getAttribute(html_names::kHrefAttr))
                  .PotentiallyDanglingMarkup());
  const auto* image = DynamicTo<Element>(anchor->nextSibling());
  ASSERT_TRUE(image);
  EXPECT_EQ("https://other.example/image.png?q=ab",
            image->getAttribute(html_names::kSrcAttr));
}

}  // namespace blink
