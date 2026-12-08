// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/raw_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/origin_trials/origin_trial_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/transform_source.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/origin_trials/origin_trial_context.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

enum class AutomaticallyFinish { kYes, kNo };

// Writes the given data (if any) to the response and then finishes it when
// an event is dispatched. Dispatching the event from an inline script lets a
// test deliver the end of the navigation body while XMLDocumentParser is
// still parsing the chunk that contains the script.
class FinishResponseListener final : public NativeEventListener {
 public:
  FinishResponseListener(SimRequest* response,
                         const String& final_data,
                         AutomaticallyFinish finish)
      : response_(response), final_data_(final_data), finish_(finish) {}

  void Invoke(ExecutionContext*, Event*) override {
    EXPECT_FALSE(was_invoked_);
    was_invoked_ = true;
    if (!final_data_.empty()) {
      response_->Write(final_data_);
    }
    if (finish_ == AutomaticallyFinish::kYes) {
      response_->Finish();
    }
  }

  bool WasInvoked() const { return was_invoked_; }

 private:
  const raw_ptr<SimRequest, UnprotectedInRelease | DanglingUntriaged> response_;
  const String final_data_;
  const AutomaticallyFinish finish_;
  bool was_invoked_ = false;
};

constexpr int kNestingDepth = 24;

// An inline script that reports the end of the response and records the
// document's readyState right afterwards, followed by a deeply nested run of
// elements with namespace declarations so that plenty of markup remains to
// be parsed after the script.
String BuildChunkAfterExternalScript(bool close_document) {
  StringBuilder markup;
  markup.Append(
      "<script>"
      "document.dispatchEvent(new Event('finish-response'));"
      "document.documentElement.setAttribute('data-ready-state',"
      " document.readyState);"
      "</script>");
  for (int i = 0; i < kNestingDepth; ++i) {
    markup.Append("<e");
    markup.AppendNumber(i);
    markup.Append(" xmlns:n");
    markup.AppendNumber(i);
    markup.Append("=\"http://example.com/ns/");
    markup.AppendNumber(i);
    markup.Append("\">");
  }
  markup.Append("<p id=\"last\">x</p>");
  for (int i = kNestingDepth - 1; i >= 0; --i) {
    markup.Append("</e");
    markup.AppendNumber(i);
    markup.Append(">");
  }
  if (close_document) {
    markup.Append("</body></html>");
  }
  return markup.ReleaseString();
}

class XMLDocumentParserSimTest : public SimTest {};

class XMLDocumentParserParameterizedSimTest
    : public SimTest,
      public testing::WithParamInterface<bool> {
 protected:
  ScopedXMLParsingRustForTest scoped_rust_{GetParam()};
};

INSTANTIATE_TEST_SUITE_P(All,
                         XMLDocumentParserParameterizedSimTest,
                         testing::Bool());

// The response of an XHTML navigation may finish while the parser is in the
// middle of a chunk, e.g. when an inline script run by the parser causes the
// remainder of the body to be consumed. The parser must defer the completion
// until the chunk has been fully parsed instead of ending the document from
// inside the script.
TEST_P(XMLDocumentParserParameterizedSimTest,
       LoadCompletionDuringInlineScript) {
  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  SimSubresourceRequest external_script("https://example.com/ext.js",
                                        "text/javascript");

  LoadURL("https://example.com/test.xhtml");

  // The external script pauses parsing until it has loaded.
  main_resource.Write(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>"
      "<script src=\"ext.js\"></script>");

  auto* listener = MakeGarbageCollected<FinishResponseListener>(
      &main_resource, /*final_data=*/String(), AutomaticallyFinish::kYes);
  GetDocument().addEventListener(AtomicString("finish-response"), listener);

  // Buffered while the parser waits for the external script.
  main_resource.Write(BuildChunkAfterExternalScript(/*close_document=*/true));

  // Resumes parsing; the buffered chunk above is parsed in one go and the
  // inline script finishes the response from within it.
  external_script.Complete("");
  test::RunPendingTasks();

  EXPECT_TRUE(listener->WasInvoked());

  // The document must not have been finished while the inline script was
  // still running.
  EXPECT_EQ(GetDocument().documentElement()->getAttribute(
                AtomicString("data-ready-state")),
            "loading");

  // The markup following the inline script must have been parsed normally.
  Element* last = GetElementById("last");
  ASSERT_TRUE(last);
  ASSERT_TRUE(last->parentElement());
  EXPECT_EQ(last->parentElement()->localName(),
            Format("e{}", kNestingDepth - 1));

  // The deferred completion must still finish the document.
  EXPECT_TRUE(GetDocument().LoadEventFinished());
}

// Same as above, but the final piece of the body arrives together with the
// completion while the parser is inside the chunk. The data must be parsed
// before the document is finished.
TEST_P(XMLDocumentParserParameterizedSimTest,
       FinalDataAndLoadCompletionDuringInlineScript) {
  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  SimSubresourceRequest external_script("https://example.com/ext.js",
                                        "text/javascript");

  LoadURL("https://example.com/test.xhtml");

  main_resource.Write(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>"
      "<script src=\"ext.js\"></script>");

  auto* listener = MakeGarbageCollected<FinishResponseListener>(
      &main_resource, /*final_data=*/"<p id=\"tail\">y</p></body></html>",
      AutomaticallyFinish::kYes);
  GetDocument().addEventListener(AtomicString("finish-response"), listener);

  main_resource.Write(BuildChunkAfterExternalScript(/*close_document=*/false));

  external_script.Complete("");
  test::RunPendingTasks();

  EXPECT_TRUE(listener->WasInvoked());

  EXPECT_EQ(GetDocument().documentElement()->getAttribute(
                AtomicString("data-ready-state")),
            "loading");

  Element* last = GetElementById("last");
  ASSERT_TRUE(last);
  ASSERT_TRUE(last->parentElement());
  EXPECT_EQ(last->parentElement()->localName(),
            Format("e{}", kNestingDepth - 1));

  // The data received together with the completion must have been parsed.
  Element* tail = GetElementById("tail");
  ASSERT_TRUE(tail);
  EXPECT_EQ(tail->parentElement(), GetDocument().body());

  EXPECT_TRUE(GetDocument().LoadEventFinished());
}

// Like LoadCompletionDuringInlineScript, but the markup after the inline
// script is not well-formed: a stray end tag followed by a deep run of
// unclosed elements with namespace declarations. The response finishing
// during the inline script must not end the document from inside the chunk;
// the parser has to fail the document in an orderly way afterwards.
TEST_P(XMLDocumentParserParameterizedSimTest,
       LoadCompletionDuringInlineScriptBadMarkup) {
  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  SimSubresourceRequest external_script("https://example.com/ext.js",
                                        "text/javascript");

  LoadURL("https://example.com/test.xhtml");

  main_resource.Write(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>"
      "<script src=\"ext.js\"></script>");

  auto* listener = MakeGarbageCollected<FinishResponseListener>(
      &main_resource, /*final_data=*/String(), AutomaticallyFinish::kYes);
  GetDocument().addEventListener(AtomicString("finish-response"), listener);

  StringBuilder markup;
  markup.Append(
      "<script>"
      "document.dispatchEvent(new Event('finish-response'));"
      "document.documentElement.setAttribute('data-ready-state',"
      " document.readyState);"
      "</script>"
      "</script>");
  for (int i = 0; i < kNestingDepth; ++i) {
    FormatTo(markup, "<e{} xmlns:n{}=\"http://example.com/ns/{}\">", i, i, i);
  }
  main_resource.Write(markup.ReleaseString());

  external_script.Complete("");
  test::RunPendingTasks();

  EXPECT_TRUE(listener->WasInvoked());

  // The document must not have been finished while the inline script was
  // still running, even though the markup afterwards fails to parse.
  EXPECT_EQ(GetDocument().documentElement()->getAttribute(
                AtomicString("data-ready-state")),
            "loading");

  // The malformed document must still reach completion.
  EXPECT_TRUE(GetDocument().LoadEventFinished());
}

// Flushing pending text inside StartElementNs() -> UpdateLeafTextNode() can
// synchronously fire a blur event on a disabled focused control inside a
// fieldset legend. If the blur listener feeds more data to the parser, the
// nested Append() must be queued until the outer StartElementNs() finishes
// creating and pushing the element onto the current node stack.
TEST_P(XMLDocumentParserParameterizedSimTest,
       ReentrantAppendDuringStartElementNs) {
  ScopedAvoidSynchronousBlurOnFieldsetChangeForTest avoid_sync_blur(false);
  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  SimSubresourceRequest external_script("https://example.com/ext.js",
                                        "text/javascript");
  LoadURL("https://example.com/test.xhtml");
  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);

  main_resource.Write(R"HTML(<?xml version="1.0" encoding="UTF-8"?>
      <html xmlns="http://www.w3.org/1999/xhtml"><body>
      <script src="ext.js"></script>)HTML");

  auto* listener = MakeGarbageCollected<FinishResponseListener>(
      &main_resource, "<span id=\"inner\">inside</span>",
      AutomaticallyFinish::kNo);
  GetDocument().addEventListener(AtomicString("finish-response"), listener);

  main_resource.Write(R"HTML(
      <fieldset><legend><input/></legend>
      <script>
      var count = 0, input = document.querySelector('input');
      input.onblur = function() {
        if (count++) {
          document.dispatchEvent(new Event('finish-response'));
          return;
        }
        input.disabled = false; input.focus(); input.disabled = true;
      };
      input.focus();
      input.disabled = true;
      </script>x<p id="outer-p" xmlns:ns="http://example.com/ns">)HTML");
  external_script.Complete("");
  test::RunPendingTasks();

  EXPECT_TRUE(listener->WasInvoked());

  main_resource.Write("</p></fieldset></body></html>");
  main_resource.Finish();
  test::RunPendingTasks();

  Element* outer_p = GetElementById("outer-p");
  ASSERT_TRUE(outer_p);
  EXPECT_EQ(
      outer_p->getAttributeNS(AtomicString("http://www.w3.org/2000/xmlns/"),
                              AtomicString("ns")),
      "http://example.com/ns");

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  EXPECT_EQ(inner->parentElement(), outer_p);
  EXPECT_TRUE(GetDocument().LoadEventFinished());
}

TEST_F(XMLDocumentParserSimTest, RustParserDisabled) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(false);

  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  LoadURL("https://example.com/test.xhtml");
  main_resource.Write(
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>Hello</body></html>");
  main_resource.Finish();

  EXPECT_FALSE(GetDocument().UsingRustXmlParserForTesting());
  ASSERT_TRUE(GetDocument().documentElement());
  EXPECT_EQ(GetDocument().documentElement()->tagName(), "html");
}

TEST_F(XMLDocumentParserSimTest, RustParserNormalXml) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(true);

  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  LoadURL("https://example.com/test.xhtml");
  main_resource.Write(
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>Hello</body></html>");
  main_resource.Finish();

  EXPECT_TRUE(GetDocument().UsingRustXmlParserForTesting());
  EXPECT_FALSE(GetDocument().GetTransformSource());
  ASSERT_TRUE(GetDocument().documentElement());
  EXPECT_EQ(GetDocument().documentElement()->tagName(), "html");
}

TEST_F(XMLDocumentParserSimTest, RustParserXsltOriginTrialAllowed) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(true);
  ScopedXSLTForTest disable_xslt(false);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  SimSubresourceRequest sheet_resource("https://example.com/sheet.xsl",
                                       "text/xsl");
  LoadURL("https://example.com/test.xml");
  GetDocument().GetExecutionContext()->GetOriginTrialContext()->AddFeature(
      mojom::blink::OriginTrialFeature::kXSLT);
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"sheet.xsl\"?>\n"
      "<root><item>Hello</item></root>");
  main_resource.Finish();

  EXPECT_TRUE(GetDocument().UsingRustXmlParserForTesting());
  EXPECT_TRUE(GetDocument().GetTransformSource());
  EXPECT_FALSE(GetDocument().documentElement());

  sheet_resource.Complete(
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
      "<xsl:template match=\"/\">"
      "<html><body><h1>Transformed</h1></body></html>"
      "</xsl:template>"
      "</xsl:stylesheet>");
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);
  ASSERT_TRUE(transformed_doc->documentElement());
  EXPECT_EQ(transformed_doc->documentElement()->tagName(), "HTML");
}

TEST_F(XMLDocumentParserSimTest, RustParserXsltOriginTrialDisallowed) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(true);
  ScopedXSLTForTest disable_xslt(false);

  SimRequest main_resource("https://example.com/test.xhtml",
                           "application/xhtml+xml");
  LoadURL("https://example.com/test.xhtml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"sheet.xsl\"?>\n"
      "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body>Hello</body></html>");
  main_resource.Finish();

  EXPECT_TRUE(GetDocument().UsingRustXmlParserForTesting());
  EXPECT_FALSE(GetDocument().GetTransformSource());
  ASSERT_TRUE(GetDocument().documentElement());
  EXPECT_EQ(GetDocument().documentElement()->tagName(), "html");
  EXPECT_EQ(GetDocument().body()->textContent(), "Hello");
}

TEST_F(XMLDocumentParserSimTest, RustParserXsltCapAlertAllowed) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(true);
  ScopedXSLTForTest disable_xslt(false);
  ScopedEnableXSLTForCAPAlertsForTest enable_cap(true);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  SimSubresourceRequest sheet_resource("https://example.com/sheet.xsl",
                                       "text/xsl");
  LoadURL("https://example.com/test.xml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"sheet.xsl\"?>\n"
      "<alert xmlns=\"urn:oasis:names:tc:emergency:cap:1.2\">\n"
      "  <info>Emergency</info>\n"
      "</alert>");
  main_resource.Finish();

  EXPECT_TRUE(GetDocument().UsingRustXmlParserForTesting());
  EXPECT_TRUE(GetDocument().IsCAPAlert());
  EXPECT_TRUE(GetDocument().GetTransformSource());
  EXPECT_FALSE(GetDocument().documentElement());

  sheet_resource.Complete(
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
      "<xsl:template match=\"/\">"
      "<html><body><h1>CAP Transformed</h1></body></html>"
      "</xsl:template>"
      "</xsl:stylesheet>");
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);
  ASSERT_TRUE(transformed_doc->documentElement());
  EXPECT_EQ(transformed_doc->documentElement()->tagName(), "HTML");
}

TEST_F(XMLDocumentParserSimTest, RustParserXsltCapAlertDisabled) {
  ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
  ScopedXMLParsingRustForTest rust_all(true);
  ScopedXSLTForTest disable_xslt(false);
  ScopedEnableXSLTForCAPAlertsForTest disable_cap(false);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  LoadURL("https://example.com/test.xml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"sheet.xsl\"?>\n"
      "<alert xmlns=\"urn:oasis:names:tc:emergency:cap:1.2\">\n"
      "  <info>Emergency</info>\n"
      "</alert>");
  main_resource.Finish();

  EXPECT_TRUE(GetDocument().UsingRustXmlParserForTesting());
  EXPECT_TRUE(GetDocument().IsCAPAlert());
  EXPECT_FALSE(GetDocument().GetTransformSource());
  EXPECT_TRUE(GetDocument().IsViewSource());
}

TEST_F(XMLDocumentParserSimTest, XsltSortWithLongLocaleIdentifier) {
  ScopedXSLTForTest enable_xslt(true);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  SimSubresourceRequest sheet_resource("https://example.com/sheet.xsl",
                                       "text/xsl");
  LoadURL("https://example.com/test.xml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"sheet.xsl\"?>\n"
      "<r><i>b</i><i>a</i></r>");
  main_resource.Finish();

  // Locale identifier whose functional equivalent fills ULOC_FULLNAME_CAPACITY
  // (157 bytes) without room for a NUL terminator, alongside standard and
  // over-capacity locale identifiers across uncached and cached collators.
  sheet_resource.Complete(
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
      "<xsl:template match=\"/\">"
      "<html><body><div id=\"result\">"
      "<xsl:for-each select=\"r/i\">"
      "<xsl:sort lang=\"de\"/>"
      "<xsl:value-of select=\".\"/>"
      "</xsl:for-each>"
      "-"
      "<xsl:for-each select=\"r/i\">"
      "<xsl:sort lang=\"de_x_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaa@collation=phonebook\"/>"
      "<xsl:value-of select=\".\"/>"
      "</xsl:for-each>"
      "-"
      "<xsl:for-each select=\"r/i\">"
      "<xsl:sort lang=\"de_x_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaa@collation=phonebook\"/>"
      "<xsl:value-of select=\".\"/>"
      "</xsl:for-each>"
      "-"
      "<xsl:for-each select=\"r/i\">"
      "<xsl:sort lang=\"de_x_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_aaaaaaaa_"
      "aaaaaaaa_aaaaa_extra@collation=phonebook\"/>"
      "<xsl:value-of select=\".\"/>"
      "</xsl:for-each>"
      "-"
      "<xsl:for-each select=\"r/i\">"
      "<xsl:sort lang=\"de\"/>"
      "<xsl:value-of select=\".\"/>"
      "</xsl:for-each>"
      "</div></body></html>"
      "</xsl:template>"
      "</xsl:stylesheet>");
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);
  Element* result = transformed_doc->getElementById(AtomicString("result"));
  ASSERT_TRUE(result);

  // The test requires building with ASan to catch a crash.
  EXPECT_EQ(result->textContent(), "ab-ab-ab-ab-ab");
}

TEST_F(XMLDocumentParserSimTest,
       XsltKeyMatchPatternStringLiteralsAndDocumentCheck) {
  ScopedXSLTForTest enable_xslt(true);

  // Verify that a key match pattern containing '[' inside a string literal
  // does not allow a subsequent union branch with a function call to compile
  // as a top-level expression or populate the document key table with
  // temporary RVT nodes.
  {
    SimRequest main_resource("https://example.com/test1.xml",
                             "application/xml");
    SimSubresourceRequest sheet_resource("https://example.com/sheet1.xsl",
                                         "text/xsl");
    LoadURL("https://example.com/test1.xml");
    main_resource.Write(
        "<?xml version=\"1.0\"?>\n"
        "<?xml-stylesheet type=\"text/xsl\" href=\"sheet1.xsl\"?>\n"
        "<root><item>sample_data</item></root>");
    main_resource.Finish();

    sheet_resource.Complete(
        "<xsl:stylesheet version=\"1.0\" "
        "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\" "
        "xmlns:e=\"http://exslt.org/common\">"
        "<xsl:key name=\"k\" "
        "match='processing-instruction(\"[\") | "
        "e:node-set(\"sample_data\")[\"]\"]' "
        "use=\".\"/>"
        "<xsl:template match=\"/\">"
        "<html><body>"
        "<xsl:if test=\"key('k', 'sample_data')\"><p id=\"p1\">1</p></xsl:if>"
        "<xsl:if test=\"key('k', 'sample_data')\"><p id=\"p2\">2</p></xsl:if>"
        "</body></html>"
        "</xsl:template>"
        "</xsl:stylesheet>");
    test::RunPendingTasks();

    Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
    ASSERT_TRUE(transformed_doc);
    EXPECT_EQ(transformed_doc->body(), nullptr);
  }

  // Verify that valid key match patterns containing '[' or '|' inside string
  // literals and union branches with leading whitespace before '/' compile
  // and match the expected nodes in the source document.
  {
    SimRequest main_resource("https://example.com/test2.xml",
                             "application/xml");
    SimSubresourceRequest sheet_resource("https://example.com/sheet2.xsl",
                                         "text/xsl");
    LoadURL("https://example.com/test2.xml");
    main_resource.Write(
        "<?xml version=\"1.0\"?>\n"
        "<?xml-stylesheet type=\"text/xsl\" href=\"sheet2.xsl\"?>\n"
        "<root>"
        "<?pi-target target-pi?>"
        "<item>first<extra>nested-extra</extra></item>"
        "<extra>root-extra</extra>"
        "</root>");
    main_resource.Finish();

    sheet_resource.Complete(
        "<xsl:stylesheet version=\"1.0\" "
        "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
        "<xsl:key name=\"k\" "
        "match=\"processing-instruction('pi-a|b') | "
        "processing-instruction('[') | "
        "processing-instruction('pi-target') | item | /*/extra\" "
        "use=\".\"/>"
        "<xsl:template match=\"/\">"
        "<html><body>"
        "<div id=\"valid\">"
        "<xsl:value-of select=\"key('k', 'target-pi')\"/>|"
        "<xsl:value-of select=\"key('k', 'firstnested-extra')\"/>|"
        "<xsl:value-of select=\"key('k', 'root-extra')\"/>|"
        "<xsl:value-of select=\"key('k', 'nested-extra')\"/>"
        "</div>"
        "</body></html>"
        "</xsl:template>"
        "</xsl:stylesheet>");
    test::RunPendingTasks();

    Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
    ASSERT_TRUE(transformed_doc);
    Element* valid = transformed_doc->getElementById(AtomicString("valid"));
    ASSERT_TRUE(valid);
    EXPECT_EQ(valid->textContent(), "target-pi|firstnested-extra|root-extra|");
  }
}

TEST_F(XMLDocumentParserSimTest, EmbeddedStylesheetInNestedEntity) {
  ScopedXSLTForTest enable_xslt(true);
  ScopedEnableXSLTForCAPAlertsForTest enable_cap(true);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  LoadURL("https://example.com/test.xml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"#style\"?>\n"
      "<!DOCTYPE alert [\n"
      "<!ENTITY inner \"<xsl:stylesheet version='1.0' xml:id='style' "
      "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
      "<xsl:template match='/'>"
      "<html><body><h1>Transformed</h1></body></html>"
      "</xsl:template></xsl:stylesheet>\">\n"
      "<!ENTITY outer \"<!--placeholder_padding_text_value-->&inner;\">\n"
      "]>\n"
      "<alert xmlns=\"urn:oasis:names:tc:emergency:cap:1.2\">\n"
      "  &outer;\n"
      "  <info>Emergency</info>\n"
      "</alert>");
  main_resource.Finish();
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);

  // The test requires building with ASan to catch a crash.
  ASSERT_TRUE(transformed_doc->documentElement());
  EXPECT_EQ(transformed_doc->documentElement()->tagName(), "HTML");
  EXPECT_EQ(transformed_doc->body()->textContent(), "Transformed");
}

TEST_F(XMLDocumentParserSimTest, EmbeddedNonStylesheetElementInNestedEntity) {
  ScopedXSLTForTest disable_xslt(false);
  ScopedEnableXSLTForCAPAlertsForTest enable_cap(true);

  SimRequest main_resource("https://example.com/test.xml", "application/xml");
  LoadURL("https://example.com/test.xml");
  main_resource.Write(
      "<?xml-stylesheet type=\"text/xsl\" href=\"#s\"?>\n"
      "<!DOCTYPE alert [\n"
      "<!ENTITY a \"<x xml:id='s'/>\">\n"
      "<!ENTITY b \"<!--placeholder_padding_text_value-->&a;\">\n"
      "]>\n"
      "<alert xmlns=\"urn:oasis:names:tc:emergency:cap:1.2\">&b;</alert>");
  main_resource.Finish();
  test::RunPendingTasks();

  EXPECT_TRUE(GetDocument().LoadEventFinished());
}

// crbug.com/586999926
TEST_F(XMLDocumentParserSimTest,
       XsltHtmlOutputEscapesAngleBracketsInUriAttributes) {
  ScopedXSLTForTest disable_xslt(false);
  ScopedEnableXSLTForCAPAlertsForTest enable_cap(true);

  SimRequest main_resource("https://example.com/cap_alert.xml",
                           "application/xml");
  SimSubresourceRequest sheet_resource("https://example.com/style.xsl",
                                       "text/xsl");
  LoadURL("https://example.com/cap_alert.xml");
  main_resource.Complete(R"XML(<?xml version="1.0"?>
<?xml-stylesheet type="text/xsl" href="style.xsl"?>
<alert xmlns="urn:oasis:names:tc:emergency:cap:1.2">
  <web>?x&lt;/noscript&gt;&lt;mark&gt;escaped&lt;/mark&gt;</web>
  <ta>?x&lt;/textarea&gt;&lt;mark&gt;escaped&lt;/mark&gt;</ta>
  <rel>?a=&lt;b&amp;c=d&gt;</rel>
  <js>javascript:void(1&lt;2&amp;&amp;3&gt;2)</js>
</alert>)XML");

  sheet_resource.Complete(R"XSL(<xsl:stylesheet version="1.0"
      xmlns:xsl="http://www.w3.org/1999/XSL/Transform"
      xmlns:cap="urn:oasis:names:tc:emergency:cap:1.2"
      exclude-result-prefixes="cap">
    <xsl:output method="html"/>
    <xsl:template match="/">
      <html>
        <head>
          <noscript><link rel="stylesheet" href="{//cap:web}"/></noscript>
        </head>
        <body>
          <div id="transformed">ok</div>
          <noscript><a href="{//cap:web}">link</a></noscript>
          <noscript><img src="{//cap:web}"/></noscript>
          <noscript><form action="{//cap:web}"></form></noscript>
          <noscript><a name="{//cap:web}">anchor</a></noscript>
          <noscript><a HREF="{//cap:web}">upper</a></noscript>
          <textarea><a href="{//cap:ta}">ta</a></textarea>
          <a id="rel-link" href="{//cap:rel}">rel</a>
          <a id="js-link" href="{//cap:js}">js</a>
        </body>
      </html>
    </xsl:template>
  </xsl:stylesheet>)XSL");
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);
  ASSERT_TRUE(transformed_doc->getElementById(AtomicString("transformed")));
  EXPECT_EQ(transformed_doc->QuerySelector(AtomicString("mark")), nullptr);

  Element* rel_link = transformed_doc->getElementById(AtomicString("rel-link"));
  ASSERT_TRUE(rel_link);
  EXPECT_EQ(rel_link->getAttribute(AtomicString("href")), "?a=<b&c=d>");

  Element* js_link = transformed_doc->getElementById(AtomicString("js-link"));
  ASSERT_TRUE(js_link);
  EXPECT_EQ(js_link->getAttribute(AtomicString("href")),
            "javascript:void(1<2&&3>2)");
}

// crbug.com/578678780
TEST_F(XMLDocumentParserSimTest,
       XsltHtmlOutputEscapesTextUnderNonRawChildOfIframe) {
  ScopedXSLTForTest disable_xslt(false);
  ScopedEnableXSLTForCAPAlertsForTest enable_cap(true);

  SimRequest main_resource("https://example.com/cap_alert.xml",
                           "application/xml");
  SimSubresourceRequest sheet_resource("https://example.com/style.xsl",
                                       "text/xsl");
  LoadURL("https://example.com/cap_alert.xml");
  main_resource.Write(
      "<?xml version=\"1.0\"?>\n"
      "<?xml-stylesheet type=\"text/xsl\" href=\"style.xsl\"?>\n"
      "<alert xmlns=\"urn:oasis:names:tc:emergency:cap:1.2\">\n"
      "  <description>&lt;/iframe&gt;&lt;script id=\"injected\"&gt;"
      "&lt;/script&gt;</description>\n"
      "</alert>");
  main_resource.Finish();

  sheet_resource.Complete(
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\" "
      "xmlns:cap=\"urn:oasis:names:tc:emergency:cap:1.2\" "
      "exclude-result-prefixes=\"cap\">"
      "<xsl:output method=\"html\"/>"
      "<xsl:template match=\"/\">"
      "<html><body>"
      "<iframe><p><xsl:value-of select=\"//cap:description\"/></p></iframe>"
      "</body></html>"
      "</xsl:template>"
      "</xsl:stylesheet>");
  test::RunPendingTasks();

  Document* transformed_doc = MainFrame().GetFrame()->GetDocument();
  ASSERT_TRUE(transformed_doc);
  ASSERT_TRUE(transformed_doc->documentElement());
  EXPECT_EQ(transformed_doc->documentElement()->tagName(), "HTML");

  // Escaped text under <p> inside <iframe> must not break out of <iframe> and
  // create a <script> element.
  EXPECT_EQ(transformed_doc->getElementById(AtomicString("injected")), nullptr);
  EXPECT_EQ(transformed_doc->QuerySelector(AtomicString("script")), nullptr);

  Element* iframe = transformed_doc->QuerySelector(AtomicString("iframe"));
  ASSERT_TRUE(iframe);
  EXPECT_EQ(iframe->textContent(),
            "<p>&lt;/iframe&gt;&lt;script id=\"injected\"&gt;"
            "&lt;/script&gt;</p>");
}

}  // namespace

}  // namespace blink
