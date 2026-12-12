// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/xml/parser/xml_document_parser.h"

#include <libxml/HTMLtree.h>
#include <libxml/dict.h>
#include <libxml/encoding.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libxml/uri.h>
#include <libxml/xmlmemory.h>
#include <libxslt/pattern.h>
#include <libxslt/transform.h>
#include <libxslt/xslt.h>
#include <libxslt/xsltInternals.h>
#include <libxslt/xsltutils.h>

#include <array>
#include <climits>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/xml/parser/xml_document_parser_rs.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

// crbug.com/932380
TEST(XMLDocumentParserTest, NodeNamespaceWithParseError) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());
  doc.SetContent(
      "<html xmlns='http://www.w3.org/1999/xhtml'>"
      "<body><d:foo/></body></html>");

  // The first child of <html> is <parseerror>, not <body>.
  auto* foo = To<Element>(doc.documentElement()->lastChild()->firstChild());
  if (RuntimeEnabledFeatures::XMLParsingRustEnabled() ||
      RuntimeEnabledFeatures::XMLRustForNonXsltEnabled()) {
    // The Rust xml parser does not generate an element for the unbound d:foo
    // prefix. The Rust xml parser also gets used when a document is created
    // without a window, as in Document::CreateForTest().
    EXPECT_FALSE(foo);
  } else {
    EXPECT_TRUE(foo->namespaceURI().IsNull()) << foo->namespaceURI();
    EXPECT_TRUE(foo->prefix().IsNull()) << foo->prefix();
    EXPECT_EQ(foo->localName(), "d:foo");
  }
}

// https://crbug.com/1239288
TEST(XMLDocumentParserTest, ParseFragmentWithUnboundNamespacePrefix) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());

  DummyExceptionStateForTesting exception;
  auto* svg = doc.createElementNS(svg_names::kNamespaceURI, AtomicString("svg"),
                                  exception);
  EXPECT_TRUE(svg);

  DocumentFragment* fragment = DocumentFragment::Create(doc);
  EXPECT_TRUE(fragment);

  // XMLDocumentParser::StartElementNs should notice that prefix "foo" does not
  // exist and map the element to the null namespace. It should not fall back to
  // the default namespace.
  EXPECT_TRUE(fragment->ParseXML("<foo:bar/>", svg, ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(fragment->HasOneChild());
  auto* bar = To<Element>(fragment->firstChild());
  EXPECT_TRUE(bar);
  EXPECT_EQ(bar->prefix(), g_null_atom);
  EXPECT_EQ(bar->namespaceURI(), g_null_atom);
  EXPECT_EQ(bar->localName(), "foo:bar");
}

class XMLDocumentParserParameterizedTest
    : public testing::Test,
      public testing::WithParamInterface<bool> {
 public:
  XMLDocumentParserParameterizedTest() : scoped_rust_(GetParam()) {}

 protected:
  ScopedXMLParsingRustForTest scoped_rust_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         XMLDocumentParserParameterizedTest,
                         testing::Bool());

// crbug.com/501740299
TEST_P(XMLDocumentParserParameterizedTest, SingleNamespaceReset) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());

  // Create an XHTML context element.
  DummyExceptionStateForTesting exception;
  const AtomicString xhtml_ns("http://www.w3.org/1999/xhtml");
  auto* div = doc.createElementNS(xhtml_ns, AtomicString("div"), exception);
  ASSERT_TRUE(div);

  DocumentFragment* fragment = DocumentFragment::Create(doc);
  // Payload with a single xmlns="".
  const char* payload = "<a xmlns=''><iframe/></a>";
  EXPECT_TRUE(fragment->ParseXML(payload, div, ASSERT_NO_EXCEPTION));

  auto* a = To<Element>(fragment->firstChild());
  ASSERT_TRUE(a);
  EXPECT_EQ(a->namespaceURI(), g_null_atom);

  auto* iframe = To<Element>(a->firstChild());
  ASSERT_TRUE(iframe);
  EXPECT_EQ(iframe->localName(), "iframe");
  EXPECT_EQ(iframe->namespaceURI(), g_null_atom)
      << "iframe should be in null namespace inherited from <a>";
}

// crbug.com/501740299
TEST_P(XMLDocumentParserParameterizedTest, NestedNamespaceReset) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());

  // Create an XHTML context element.
  DummyExceptionStateForTesting exception;
  const AtomicString xhtml_ns("http://www.w3.org/1999/xhtml");
  auto* div = doc.createElementNS(xhtml_ns, AtomicString("div"), exception);
  ASSERT_TRUE(div);

  DocumentFragment* fragment = DocumentFragment::Create(doc);
  // Payload with nested xmlns="".
  // The outer <a> resets the namespace to null.
  // The inner <b> also resets the namespace to null.
  // Verification that closing </b> doesn't clear the reset state for outer <a>.
  const char* payload = "<a xmlns=''><b xmlns=''>x</b><iframe/></a>";
  EXPECT_TRUE(fragment->ParseXML(payload, div, ASSERT_NO_EXCEPTION));

  // Structure: fragment -> <a> -> [<b>, <iframe>]
  auto* a = To<Element>(fragment->firstChild());
  ASSERT_TRUE(a);
  EXPECT_EQ(a->localName(), "a");
  EXPECT_EQ(a->namespaceURI(), g_null_atom);

  auto* b = To<Element>(a->firstChild());
  ASSERT_TRUE(b);
  EXPECT_EQ(b->localName(), "b");
  EXPECT_EQ(b->namespaceURI(), g_null_atom);

  auto* iframe = To<Element>(b->nextSibling());
  ASSERT_TRUE(iframe);
  EXPECT_EQ(iframe->localName(), "iframe");

  // Verify that the iframe correctly inherits the null namespace from <a>,
  // ensuring that the inner <b> declaration didn't clobber the reset state.
  EXPECT_EQ(iframe->namespaceURI(), g_null_atom)
      << "iframe should be in null namespace due to outer <a> reset";
}

static xmlCharEncError flushCrashConvert(void* vctxt,
                                         unsigned char* out,
                                         int* outlen,
                                         const unsigned char* in,
                                         int* inlen,
                                         int flush) {
  int toCopy = *inlen;
  if (!flush && toCopy > 0) {
    toCopy--;
  }
  if (toCopy > *outlen) {
    toCopy = *outlen;
  }
  // SAFETY: This implements a libxml2 callback interface using raw pointer
  // arguments, where safe spans are not possible. toCopy is bounded by the
  // buffer sizes of both in and out.
  UNSAFE_BUFFERS(memcpy(out, in, toCopy));
  *inlen = toCopy;
  *outlen = toCopy;
  return XML_ENC_ERR_SUCCESS;
}

static xmlParserErrors flushCrashConvImpl(void* vctxt,
                                          const char* name,
                                          xmlCharEncFlags flags,
                                          xmlCharEncodingHandler** out) {
  if (std::string_view(name) != "flush-crash") {
    return XML_ERR_UNSUPPORTED_ENCODING;
  }

  return xmlCharEncNewCustomHandler(name, flushCrashConvert, nullptr, nullptr,
                                    nullptr, nullptr, out);
}

TEST(XMLDocumentParserTest, ReproICUFlushCrash) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();

  xmlParserCtxtPtr ctxt = xmlNewParserCtxt();
  xmlCtxtSetCharEncConvImpl(ctxt, flushCrashConvImpl, nullptr);

  // XML document with a trailing space that decodes only on flush.
  std::string xml = "<?xml version=\"1.0\" encoding=\"flush-crash\"?><root/> ";

  xmlDocPtr xml_doc = xmlCtxtReadMemory(
      ctxt, xml.data(), static_cast<int>(xml.size()), "http://example.com",
      nullptr,
      XML_PARSE_NOENT | XML_PARSE_DTDLOAD | XML_PARSE_DTDATTR |
          XML_PARSE_NOCDATA | XML_PARSE_HUGE);

  if (xml_doc) {
    xmlFreeDoc(xml_doc);
  }
  EXPECT_EQ(ctxt->errNo, XML_ERR_OK);
  xmlFreeParserCtxt(ctxt);
}

TEST(XMLDocumentParserTest, FlushTrailingNonWhitespaceIsDocumentEndError) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();

  xmlParserCtxtPtr ctxt = xmlNewParserCtxt();
  xmlCtxtSetCharEncConvImpl(ctxt, flushCrashConvImpl, nullptr);

  // XML document with trailing non-whitespace that decodes only on flush.
  std::string xml = "<?xml version=\"1.0\" encoding=\"flush-crash\"?><root/>x";

  xmlDocPtr xml_doc = xmlCtxtReadMemory(
      ctxt, xml.data(), static_cast<int>(xml.size()), "http://example.com",
      nullptr,
      XML_PARSE_NOENT | XML_PARSE_DTDLOAD | XML_PARSE_DTDATTR |
          XML_PARSE_NOCDATA | XML_PARSE_HUGE);

  if (xml_doc) {
    xmlFreeDoc(xml_doc);
  }
  EXPECT_EQ(ctxt->errNo, XML_ERR_DOCUMENT_END);
  xmlFreeParserCtxt(ctxt);
}

TEST(XMLDocumentParserTest, ChunkedParsingWithPauseRust) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());

  ScopedXMLParsingRustForTest scoped_rust(true);

  ScriptableDocumentParser* parser =
      MakeGarbageCollected<XMLDocumentParserRs>(doc, nullptr);

  // 1. Append first incomplete chunk. This sets carry_unbalanced_root_error_.
  parser->Append("<root><child>");

  // 2. Simulate a pending stylesheet that blocks the parser.
  parser->DidAddPendingParserBlockingStylesheet();

  // 3. Append second chunk that closes elements.
  // This will trigger EndElementNs, which calls
  // CheckIfBlockingStyleSheetAdded() and pauses the parser.
  parser->Append("</child></root>");

  parser->Finish();

  EXPECT_TRUE(parser->WellFormed());
}

TEST(XMLDocumentParserTest, RustParserInstantiation) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();

  {
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
    ScopedXMLParsingRustForTest rust_all(false);
    DocumentParser* parser = doc.CreateParser();
    EXPECT_FALSE(doc.UsingRustXmlParserForTesting());
    EXPECT_TRUE(parser);
  }

  {
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    ScopedXMLRustForNonXsltForTest rust_non_xslt(false);
    ScopedXMLParsingRustForTest rust_all(true);
    DocumentParser* parser = doc.CreateParser();
    EXPECT_TRUE(doc.UsingRustXmlParserForTesting());
    EXPECT_TRUE(parser);
  }

  {
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    ScopedXMLRustForNonXsltForTest rust_non_xslt(true);
    ScopedXMLParsingRustForTest rust_all(false);
    DocumentParser* parser = doc.CreateParser();
    EXPECT_TRUE(doc.UsingRustXmlParserForTesting());
    EXPECT_TRUE(parser);
  }
}

namespace {

void IgnoreXsltError(void*, const char*, ...) {}

class ScopedXmlAllocHooks {
 public:
  ScopedXmlAllocHooks(xmlDictPtr dict, size_t fail_size) {
    xmlInitParser();
    CHECK_EQ(0, xmlMemGet(&orig_free_, &orig_malloc_, &orig_realloc_,
                          &orig_strdup_));
    active_dict_ = dict;
    fail_size_ = fail_size;
    failed_alloc_count_ = 0;
    unexpected_dict_op_count_ = 0;
    CHECK_EQ(0, xmlMemSetup(&FreeHook, &MallocHook, &ReallocHook, &StrdupHook));
  }

  ~ScopedXmlAllocHooks() {
    CHECK_EQ(
        0, xmlMemSetup(orig_free_, orig_malloc_, orig_realloc_, orig_strdup_));
    active_dict_ = nullptr;
    fail_size_ = 0;
  }

  ScopedXmlAllocHooks(const ScopedXmlAllocHooks&) = delete;
  ScopedXmlAllocHooks& operator=(const ScopedXmlAllocHooks&) = delete;

  void SetFailSize(size_t fail_size) { fail_size_ = fail_size; }
  size_t failed_alloc_count() const { return failed_alloc_count_; }
  size_t unexpected_dict_op_count() const { return unexpected_dict_op_count_; }

 private:
  static void FreeHook(void* ptr) {
    if (ptr && active_dict_ &&
        xmlDictOwns(active_dict_, static_cast<const xmlChar*>(ptr))) {
      ++unexpected_dict_op_count_;
      ADD_FAILURE() << "xmlFree invoked on dictionary-owned string";
      return;
    }
    orig_free_(ptr);
  }

  static void* MallocHook(size_t size) {
    if (fail_size_ != 0 && size == fail_size_) {
      ++failed_alloc_count_;
      return nullptr;
    }
    return orig_malloc_(size);
  }

  static void* ReallocHook(void* ptr, size_t size) {
    if (ptr && active_dict_ &&
        xmlDictOwns(active_dict_, static_cast<const xmlChar*>(ptr))) {
      ++unexpected_dict_op_count_;
      ADD_FAILURE() << "xmlRealloc invoked on dictionary-owned string";
      return nullptr;
    }
    return orig_realloc_(ptr, size);
  }

  static char* StrdupHook(const char* str) { return orig_strdup_(str); }

  inline static thread_local xmlFreeFunc orig_free_ = nullptr;
  inline static thread_local xmlMallocFunc orig_malloc_ = nullptr;
  inline static thread_local xmlReallocFunc orig_realloc_ = nullptr;
  inline static thread_local xmlStrdupFunc orig_strdup_ = nullptr;
  inline static thread_local xmlDictPtr active_dict_ = nullptr;
  inline static thread_local size_t fail_size_ = 0;
  inline static thread_local size_t failed_alloc_count_ = 0;
  inline static thread_local size_t unexpected_dict_op_count_ = 0;
};

std::string BuildCoalescingStylesheet(const std::string& literal_text,
                                      const std::string& appended_text,
                                      bool use_copy_of) {
  const std::string variable_decl =
      use_copy_of
          ? "<xsl:variable name=\"chunk\">" + appended_text + "</xsl:variable>"
          : "<xsl:variable name=\"chunk\" select=\"'" + appended_text + "'\"/>";
  const std::string append_instruction =
      use_copy_of ? "<xsl:copy-of select=\"$chunk\"/>"
                  : "<xsl:value-of select=\"$chunk\"/>";
  return "<?xml version=\"1.0\"?>"
         "<xsl:stylesheet version=\"1.0\" "
         "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">" +
         variable_decl +
         "<xsl:variable name=\"reference\">placeholder_text</xsl:variable>"
         "<xsl:template match=\"/\">"
         "<out>" +
         literal_text + append_instruction +
         "<xsl:value-of select=\"'_suffix'\"/>"
         "<item><xsl:value-of select=\"$reference\"/></item>"
         "</out>"
         "</xsl:template>"
         "</xsl:stylesheet>";
}

std::string SerializeAsHTML(const char* xml) {
  xmlDocPtr doc = xmlReadMemory(xml, static_cast<int>(std::strlen(xml)),
                                "test.xml", nullptr, 0);
  EXPECT_NE(doc, nullptr);
  if (!doc) {
    return {};
  }
  xmlBufferPtr xml_buf = xmlBufferCreate();
  EXPECT_NE(xml_buf, nullptr);
  xmlOutputBufferPtr out_buf = xmlOutputBufferCreateBuffer(xml_buf, nullptr);
  EXPECT_NE(out_buf, nullptr);
  htmlDocContentDumpFormatOutput(out_buf, doc, nullptr, 0);
  xmlOutputBufferFlush(out_buf);
  std::string result(reinterpret_cast<const char*>(xmlBufferContent(xml_buf)),
                     xmlBufferLength(xml_buf));
  xmlOutputBufferClose(out_buf);
  xmlBufferFree(xml_buf);
  xmlFreeDoc(doc);
  return result;
}

}  // namespace

TEST(XMLDocumentParserTest, XsltTextCoalescingAllocationFailure) {
  test::TaskEnvironment task_environment;

  constexpr size_t kLiteralLen = 128;
  constexpr size_t kAppendedLen = 4096;
  // xmlStrncatNew allocates literal length + appended length + NUL terminator.
  constexpr size_t kMergedAllocSize = kLiteralLen + kAppendedLen + 1;

  const std::string literal_text(kLiteralLen, 'D');
  const std::string appended_text(kAppendedLen, 'A');
  const std::string source_xml = "<?xml version=\"1.0\"?><root/>";

  xmlDocPtr source_doc =
      xmlReadMemory(source_xml.data(), static_cast<int>(source_xml.size()),
                    "source.xml", nullptr, XML_PARSE_NOENT);
  ASSERT_NE(nullptr, source_doc);

  for (bool use_copy_of : {false, true}) {
    const std::string stylesheet_xml =
        BuildCoalescingStylesheet(literal_text, appended_text, use_copy_of);
    xmlDocPtr style_doc = xmlReadMemory(
        stylesheet_xml.data(), static_cast<int>(stylesheet_xml.size()),
        "style.xsl", nullptr, XML_PARSE_NOENT | XML_PARSE_NOCDATA);
    ASSERT_NE(nullptr, style_doc);
    xsltStylesheetPtr sheet = xsltParseStylesheetDoc(style_doc);
    ASSERT_NE(nullptr, sheet);
    ASSERT_NE(nullptr, sheet->dict);

    const xmlChar* dict_reference = xmlDictExists(
        sheet->dict, reinterpret_cast<const xmlChar*>("placeholder_text"), -1);
    ASSERT_NE(nullptr, dict_reference);

    // 1. Failing the initial coalescing allocation onto a dictionary-backed
    // text node must abort cleanly without passing the dictionary pointer to
    // xmlRealloc on subsequent text appends.
    {
      xsltTransformContextPtr ctxt = xsltNewTransformContext(sheet, source_doc);
      ASSERT_NE(nullptr, ctxt);
      ASSERT_NE(nullptr, ctxt->dict);
      xsltSetTransformErrorFunc(ctxt, nullptr, &IgnoreXsltError);

      xmlDocPtr result_doc = nullptr;
      {
        ScopedXmlAllocHooks hooks(ctxt->dict, kMergedAllocSize);
        result_doc = xsltApplyStylesheetUser(sheet, source_doc, nullptr,
                                             nullptr, nullptr, ctxt);
        EXPECT_GE(hooks.failed_alloc_count(), 1u);
        EXPECT_EQ(0u, hooks.unexpected_dict_op_count());
      }
      EXPECT_EQ(nullptr, result_doc);
      EXPECT_EQ(XSLT_STATE_ERROR, ctxt->state);
      EXPECT_STREQ("placeholder_text",
                   reinterpret_cast<const char*>(dict_reference));
      if (result_doc) {
        xmlFreeDoc(result_doc);
      }
      xsltFreeTransformContext(ctxt);
    }

    // 2. Directly verify that a failed append onto a dictionary-backed node
    // clears a non-null ctxt->lasttext from an earlier node and allows a
    // subsequent append to allocate a fresh heap buffer cleanly.
    {
      xsltTransformContextPtr ctxt = xsltNewTransformContext(sheet, source_doc);
      ASSERT_NE(nullptr, ctxt);
      xsltSetTransformErrorFunc(ctxt, nullptr, &IgnoreXsltError);

      xmlDocPtr out_doc = xmlNewDoc(reinterpret_cast<const xmlChar*>("1.0"));
      ASSERT_NE(nullptr, out_doc);
      out_doc->dict = ctxt->dict;
      xmlDictReference(ctxt->dict);
      ctxt->output = out_doc;

      xmlNodePtr root = xmlNewDocNode(
          out_doc, nullptr, reinterpret_cast<const xmlChar*>("r"), nullptr);
      ASSERT_NE(nullptr, root);
      xmlDocSetRootElement(out_doc, root);

      xmlNodePtr other_elem = xmlNewDocNode(
          out_doc, nullptr, reinterpret_cast<const xmlChar*>("other"), nullptr);
      ASSERT_NE(nullptr, other_elem);
      ASSERT_NE(nullptr,
                xsltCopyTextString(ctxt, other_elem,
                                   reinterpret_cast<const xmlChar*>("seed"),
                                   /*noescape=*/0));
      ASSERT_NE(nullptr, ctxt->lasttext);

      xmlNodePtr dict_text = xmlNewTextLen(nullptr, 0);
      ASSERT_NE(nullptr, dict_text);
      xmlFree(dict_text->content);
      dict_text->content = const_cast<xmlChar*>(dict_reference);
      ASSERT_NE(nullptr, xmlAddChild(root, dict_text));

      {
        // "placeholder_text" (16) + "_extra" (6) + NUL (1) = 23 bytes.
        ScopedXmlAllocHooks hooks(ctxt->dict, 23u);
        EXPECT_EQ(nullptr,
                  xsltCopyTextString(ctxt, root,
                                     reinterpret_cast<const xmlChar*>("_extra"),
                                     /*noescape=*/0));
        EXPECT_EQ(nullptr, ctxt->lasttext);
        EXPECT_EQ(XSLT_STATE_ERROR, ctxt->state);
        EXPECT_EQ(dict_reference, dict_text->content);

        hooks.SetFailSize(0u);
        xmlNodePtr updated = xsltCopyTextString(
            ctxt, root, reinterpret_cast<const xmlChar*>("_next"),
            /*noescape=*/0);
        ASSERT_NE(nullptr, updated);
        EXPECT_EQ(0u, hooks.unexpected_dict_op_count());
        EXPECT_STREQ("placeholder_text_next",
                     reinterpret_cast<const char*>(updated->content));
        EXPECT_STREQ("placeholder_text",
                     reinterpret_cast<const char*>(dict_reference));
      }

      xmlFreeNode(other_elem);
      xmlFreeDoc(out_doc);
      xsltFreeTransformContext(ctxt);
    }

    // 3. Normal coalescing with the same stylesheet must succeed and preserve
    // both concatenated output and sibling dictionary entries.
    {
      xsltTransformContextPtr ctxt = xsltNewTransformContext(sheet, source_doc);
      ASSERT_NE(nullptr, ctxt);
      xmlDocPtr result_doc = nullptr;
      {
        ScopedXmlAllocHooks hooks(ctxt->dict, /*fail_size=*/0);
        result_doc = xsltApplyStylesheetUser(sheet, source_doc, nullptr,
                                             nullptr, nullptr, ctxt);
        EXPECT_EQ(0u, hooks.unexpected_dict_op_count());
      }
      ASSERT_NE(nullptr, result_doc);
      EXPECT_EQ(XSLT_STATE_OK, ctxt->state);

      xmlNodePtr root = xmlDocGetRootElement(result_doc);
      ASSERT_NE(nullptr, root);
      ASSERT_NE(nullptr, root->children);
      EXPECT_EQ(XML_TEXT_NODE, root->children->type);
      const std::string expected_text =
          literal_text + appended_text + "_suffix";
      ASSERT_NE(nullptr, root->children->content);
      EXPECT_EQ(expected_text,
                reinterpret_cast<const char*>(root->children->content));

      ASSERT_NE(nullptr, root->last);
      xmlChar* item_text = xmlNodeGetContent(root->last);
      ASSERT_NE(nullptr, item_text);
      EXPECT_STREQ("placeholder_text",
                   reinterpret_cast<const char*>(item_text));
      xmlFree(item_text);

      xmlFreeDoc(result_doc);
      xsltFreeTransformContext(ctxt);
    }

    xsltFreeStylesheet(sheet);
  }

  xmlFreeDoc(source_doc);
}

TEST(XMLDocumentParserTest, XsltTextCoalescingEmptyNode) {
  test::TaskEnvironment task_environment;

  const std::string stylesheet_xml =
      "<?xml version=\"1.0\"?>"
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
      "<xsl:template match=\"/\"><out/></xsl:template>"
      "</xsl:stylesheet>";
  const std::string source_xml = "<?xml version=\"1.0\"?><root/>";

  xmlDocPtr style_doc = xmlReadMemory(stylesheet_xml.data(),
                                      static_cast<int>(stylesheet_xml.size()),
                                      "style.xsl", nullptr, XML_PARSE_NOENT);
  ASSERT_NE(nullptr, style_doc);
  xsltStylesheetPtr sheet = xsltParseStylesheetDoc(style_doc);
  ASSERT_NE(nullptr, sheet);

  xmlDocPtr source_doc =
      xmlReadMemory(source_xml.data(), static_cast<int>(source_xml.size()),
                    "source.xml", nullptr, XML_PARSE_NOENT);
  ASSERT_NE(nullptr, source_doc);

  xsltTransformContextPtr ctxt = xsltNewTransformContext(sheet, source_doc);
  ASSERT_NE(nullptr, ctxt);

  xmlDocPtr out_doc = xmlNewDoc(reinterpret_cast<const xmlChar*>("1.0"));
  ASSERT_NE(nullptr, out_doc);
  ctxt->output = out_doc;

  xmlNodePtr first_elem = xmlNewDocNode(
      out_doc, nullptr, reinterpret_cast<const xmlChar*>("first"), nullptr);
  ASSERT_NE(nullptr, first_elem);
  xmlDocSetRootElement(out_doc, first_elem);

  // Populate lasttsize and lasttuse via normal text coalescing on first_elem.
  ASSERT_NE(nullptr,
            xsltCopyTextString(ctxt, first_elem,
                               reinterpret_cast<const xmlChar*>("initial_text"),
                               /*noescape=*/0));
  ASSERT_NE(nullptr,
            xsltCopyTextString(ctxt, first_elem,
                               reinterpret_cast<const xmlChar*>("_extended"),
                               /*noescape=*/0));
  ASSERT_GT(ctxt->lasttsize, ctxt->lasttuse);
  ASSERT_GT(ctxt->lasttuse, 0);

  // Attach a second element with an empty text node (content == nullptr) while
  // ctxt->lasttext is reset to nullptr, leaving stale lasttsize/lasttuse.
  xmlNodePtr second_elem = xmlNewDocNode(
      out_doc, nullptr, reinterpret_cast<const xmlChar*>("second"), nullptr);
  ASSERT_NE(nullptr, second_elem);
  ASSERT_NE(nullptr, xmlAddChild(first_elem, second_elem));

  xmlNodePtr empty_text = xmlNewDocText(out_doc, nullptr);
  ASSERT_NE(nullptr, empty_text);
  ASSERT_EQ(nullptr, empty_text->content);
  ASSERT_NE(nullptr, xmlAddChild(second_elem, empty_text));
  ctxt->lasttext = nullptr;

  xmlNodePtr updated = xsltCopyTextString(
      ctxt, second_elem, reinterpret_cast<const xmlChar*>("sample_data"),
      /*noescape=*/0);
  ASSERT_EQ(empty_text, updated);
  ASSERT_NE(nullptr, empty_text->content);
  EXPECT_STREQ("sample_data",
               reinterpret_cast<const char*>(empty_text->content));

  xmlFreeDoc(out_doc);
  xsltFreeTransformContext(ctxt);
  xmlFreeDoc(source_doc);
  xsltFreeStylesheet(sheet);
}

TEST(XMLDocumentParserTest, URIEscapeStrClampedCapacityHeadroom) {
  // Verify normal URI escaping behavior.
  xmlChar* small =
      xmlURIEscapeStr(BAD_CAST "http://example.com/a b", BAD_CAST ":/");
  ASSERT_NE(small, nullptr);
  EXPECT_STREQ(reinterpret_cast<const char*>(small),
               "http://example.com/a%20b");
  xmlFree(small);

  // With maxItems = 100, construct an input of length 46 (initial capacity
  // 46 + 20 = 66) whose growth sequence 66 -> 99 clamps to 100 when output
  // offset reaches 97, leaving insufficient headroom (100 - 97 <= 3) for a
  // 3-byte percent-escape plus NUL terminator.
  constexpr int kMaxItems = 100;
  constexpr size_t kUnescapedCount = 19;
  constexpr size_t kEscapedCount = 26;
  std::string input(kUnescapedCount + kEscapedCount, ' ');
  std::fill_n(input.begin(), kUnescapedCount, 'a');

  // Length 45 (19 'a' + 26 ' ') fits in capacity 99 (97 bytes + NUL).
  xmlChar* ok = xmlURIEscapeStrWithMaxItemsForTesting(
      reinterpret_cast<const xmlChar*>(input.c_str()), nullptr, kMaxItems);
  ASSERT_NE(ok, nullptr);
  xmlFree(ok);

  // Adding one more character triggers reallocation at out == 97, where
  // xmlGrowCapacity(99, 1, 1, 100) clamps to 100 and 100 - 97 <= 3 fails.
  input.push_back('a');
  xmlChar* escaped = xmlURIEscapeStrWithMaxItemsForTesting(
      reinterpret_cast<const xmlChar*>(input.c_str()), nullptr, kMaxItems);
  EXPECT_EQ(escaped, nullptr);
  if (escaped) {
    xmlFree(escaped);
  }

  // Verify that an initial string length of maxItems - 20 succeeds, while
  // maxItems - 20 + 1 is rejected before allocation.
  input.assign(kMaxItems - 20, 'a');
  ok = xmlURIEscapeStrWithMaxItemsForTesting(
      reinterpret_cast<const xmlChar*>(input.c_str()), nullptr, kMaxItems);
  ASSERT_NE(ok, nullptr);
  xmlFree(ok);

  input.push_back('a');
  escaped = xmlURIEscapeStrWithMaxItemsForTesting(
      reinterpret_cast<const xmlChar*>(input.c_str()), nullptr, kMaxItems);
  EXPECT_EQ(escaped, nullptr);
  if (escaped) {
    xmlFree(escaped);
  }
}

// crbug.com/586999926
TEST(XMLDocumentParserTest, HtmlSerializeUriEscapesAngleBrackets) {
  auto serialize_as_html = [](std::string_view xml) -> std::string {
    xmlDocPtr doc = xmlReadMemory(xml.data(), static_cast<int>(xml.size()),
                                  "test.xml", nullptr, 0);
    EXPECT_NE(doc, nullptr);
    if (!doc) {
      return {};
    }
    xmlBufferPtr xml_buf = xmlBufferCreate();
    EXPECT_NE(xml_buf, nullptr);
    xmlOutputBufferPtr out_buf = xmlOutputBufferCreateBuffer(xml_buf, nullptr);
    EXPECT_NE(out_buf, nullptr);
    htmlDocContentDumpFormatOutput(out_buf, doc, nullptr, 0);
    xmlOutputBufferFlush(out_buf);
    std::string result(reinterpret_cast<const char*>(xmlBufferContent(xml_buf)),
                       xmlBufferLength(xml_buf));
    xmlOutputBufferClose(out_buf);
    xmlBufferFree(xml_buf);
    xmlFreeDoc(doc);
    return result;
  };

  // All four URI attributes (href, src, action, a[name]) and uppercase HREF
  // must escape '<' and '>' alongside '"' and '&'.
  EXPECT_EQ(serialize_as_html(
                "<a href=\"?x&lt;/noscript&gt;&lt;mark&gt;m&lt;/mark&gt;"
                "&amp;q=&quot;1&quot;\">x</a>"),
            "<a href=\"?x&lt;/noscript&gt;&lt;mark&gt;m&lt;/mark&gt;"
            "&amp;q=&quot;1&quot;\">x</a>\n");
  EXPECT_EQ(
      serialize_as_html("<img src=\"?a=&lt;1&gt;&amp;b=&quot;2&quot;\"/>"),
      "<img src=\"?a=&lt;1&gt;&amp;b=&quot;2&quot;\">\n");
  EXPECT_EQ(
      serialize_as_html("<form action=\"?a=&lt;1&gt;&amp;b=&quot;2&quot;\"/>"),
      "<form action=\"?a=&lt;1&gt;&amp;b=&quot;2&quot;\"></form>\n");
  EXPECT_EQ(
      serialize_as_html("<a name=\"id&lt;1&gt;&amp;&quot;2&quot;\">x</a>"),
      "<a name=\"id&lt;1&gt;&amp;&quot;2&quot;\">x</a>\n");
  EXPECT_EQ(serialize_as_html("<a HREF=\"?a=&lt;1&gt;\">x</a>"),
            "<a HREF=\"?a=&lt;1&gt;\">x</a>\n");

  // Preserve %HH escaping for space, TAB, LF, and non-ASCII UTF-8 bytes
  // alongside '&lt;'/'&gt;' escaping.
  EXPECT_EQ(
      serialize_as_html("<a href=\"a b&#9;c&#10;d&lt;e&gt;\xC3\xA9\">x</a>"),
      "<a href=\"a%20b%09c%0Ad&lt;e&gt;%C3%A9\">x</a>\n");

  // Leading HTML whitespace is preserved verbatim, followed by escaped '<'/'>'.
  EXPECT_EQ(serialize_as_html("<a href=\" &#9;&#10;x&lt;y&gt;z\">x</a>"),
            "<a href=\" \t\nx&lt;y&gt;z\">x</a>\n");

  // Namespaced attributes continue to escape '<' and '>'.
  EXPECT_EQ(
      serialize_as_html("<a xmlns:q=\"urn:example\" q:href=\"?a=&lt;1&gt;\">"
                        "x</a>"),
      "<a xmlns:q=\"urn:example\" q:href=\"?a=&lt;1&gt;\">x</a>\n");

  // Comment-like wrappers inside URI and non-URI attributes are escaped
  // (no legacy SSI pass-through).
  EXPECT_EQ(serialize_as_html("<a href=\"&lt;!--&lt;/noscript&gt;--&gt;\" "
                              "title=\"&lt;!--&lt;/noscript&gt;--&gt;\">x</a>"),
            "<a href=\"&lt;!--&lt;/noscript&gt;--&gt;\" "
            "title=\"&lt;!--&lt;/noscript&gt;--&gt;\">x</a>\n");
}

// crbug.com/578678780
TEST(XMLDocumentParserTest,
     HtmlSerializerEscapesTextUnderNonRawChildOfRawTextElement) {
  // Text under a non-raw child (<p>) of a raw-text element (<iframe>) must be
  // escaped, rather than inheriting raw-text mode from the ancestor.
  EXPECT_EQ(
      SerializeAsHTML(
          "<iframe><p>&lt;/iframe&gt;&lt;script&gt;alert(1)&lt;/script&gt;"
          "</p></iframe>"),
      "<iframe><p>&lt;/iframe&gt;&lt;script&gt;alert(1)&lt;/script&gt;"
      "</p></iframe>\n");

  // Direct text child of a raw-text element remains unescaped.
  EXPECT_EQ(SerializeAsHTML("<iframe>&lt;raw&gt;</iframe>"),
            "<iframe><raw></iframe>\n");

  // Text under a non-raw child is escaped, while sibling text directly under
  // the raw-text element after the child remains unescaped.
  EXPECT_EQ(SerializeAsHTML(
                "<iframe><p>&lt;escaped&gt;</p>&lt;raw-after&gt;</iframe>"),
            "<iframe><p>&lt;escaped&gt;</p><raw-after></iframe>\n");

  // Deeply nested non-raw children under a raw-text element are escaped.
  EXPECT_EQ(SerializeAsHTML(
                "<noframes><div><p>&lt;/noframes&gt;&lt;img/&gt;</p></div>"
                "</noframes>"),
            "<noframes><div><p>&lt;/noframes&gt;&lt;img/&gt;</p></div>"
            "</noframes>\n");

  // Namespaced elements are not HTML raw-text elements, so text is escaped.
  EXPECT_EQ(SerializeAsHTML(
                "<ns:iframe xmlns:ns=\"urn:test\">&lt;escaped&gt;</ns:iframe>"),
            "<ns:iframe xmlns:ns=\"urn:test\">&lt;escaped&gt;</ns:iframe>\n");
}

namespace {

bool NodeListContainsCDataSection(xmlNodePtr node) {
  for (xmlNodePtr cur = node; cur != nullptr; cur = cur->next) {
    if (cur->type == XML_CDATA_SECTION_NODE) {
      return true;
    }
    if (cur->type != XML_ENTITY_REF_NODE &&
        NodeListContainsCDataSection(cur->children)) {
      return true;
    }
  }
  return false;
}

bool DocContainsCDataSection(xmlDocPtr doc) {
  return doc && NodeListContainsCDataSection(doc->children);
}

struct XsltTransformOutput {
  std::optional<xmlElementType> doc_type;
  bool has_cdata = false;
  std::string serialized;
};

XsltTransformOutput RunLibxsltTransform(const std::string& stylesheet_xml,
                                        const std::string& source_xml) {
  XsltTransformOutput result;
  xmlDocPtr style_doc = xmlReadMemory(
      stylesheet_xml.data(), static_cast<int>(stylesheet_xml.size()),
      "style.xsl", nullptr,
      XML_PARSE_NOENT | XML_PARSE_DTDATTR | XML_PARSE_NOWARNING |
          XML_PARSE_NOCDATA);
  EXPECT_NE(nullptr, style_doc);
  if (!style_doc) {
    return result;
  }
  xsltStylesheetPtr sheet = xsltParseStylesheetDoc(style_doc);
  EXPECT_NE(nullptr, sheet);
  if (!sheet) {
    xmlFreeDoc(style_doc);
    return result;
  }
  sheet->omitXmlDeclaration = 1;

  xmlDocPtr source_doc =
      xmlReadMemory(source_xml.data(), static_cast<int>(source_xml.size()),
                    "source.xml", nullptr, XSLT_PARSE_OPTIONS | XML_PARSE_HUGE);
  EXPECT_NE(nullptr, source_doc);
  if (!source_doc) {
    xsltFreeStylesheet(sheet);
    return result;
  }

  xsltTransformContextPtr ctxt = xsltNewTransformContext(sheet, source_doc);
  EXPECT_NE(nullptr, ctxt);
  if (ctxt) {
    xmlDocPtr res = xsltApplyStylesheetUser(sheet, source_doc, nullptr, nullptr,
                                            nullptr, ctxt);
    EXPECT_NE(nullptr, res);
    if (res) {
      result.doc_type = res->type;
      result.has_cdata = DocContainsCDataSection(res);
      xmlChar* out = nullptr;
      int out_len = 0;
      EXPECT_GE(xsltSaveResultToString(&out, &out_len, res, sheet), 0);
      if (out) {
        result.serialized.assign(reinterpret_cast<const char*>(out),
                                 static_cast<size_t>(out_len));
        xmlFree(out);
      }
      xmlFreeDoc(res);
    }
    xsltFreeTransformContext(ctxt);
  }

  xmlFreeDoc(source_doc);
  xsltFreeStylesheet(sheet);
  return result;
}

}  // namespace

// https://crbug.com/581418287
TEST(XMLDocumentParserTest, XsltImplicitHtmlCdataSectionElementsEscaped) {
  test::TaskEnvironment task_environment;
  const std::string source_xml =
      "<r>"
      "<code>&lt;span id=\"inner\"&gt;sample&lt;/span&gt;</code>"
      "<js>1 &lt; 2 &amp;&amp; 3 &gt; 1</js>"
      "</r>";

  struct TestCase {
    const char* name;
    const char* ns_decls;
    const char* cdata_elements;
    const char* body;
    const char* expected_substring;
    const char* forbidden_substring;
  };

  const TestCase kCases[] = {
      {"value-of", "", "pre",
       "<xsl:template match=\"/\"><html><body>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"copy-of-text", "", "pre",
       "<xsl:template match=\"/\"><html><body>"
       "<pre><xsl:copy-of select=\"/r/code/text()\"/></pre>"
       "</body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"literal-text", "", "pre",
       "<xsl:template match=\"/\"><html><body>"
       "<pre>lit &lt;span id=\"inner\"&gt;x&lt;/span&gt;</pre>"
       "</body></html></xsl:template>",
       "lit &lt;span id=\"inner\"&gt;x&lt;/span&gt;", "<span id=\"inner\">"},
      {"xsl-text", "", "pre",
       "<xsl:template match=\"/\"><html><body>"
       "<pre><xsl:text>&lt;span id=\"inner\"&gt;t&lt;/span&gt;</xsl:text></pre>"
       "</body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;t&lt;/span&gt;", "<span id=\"inner\">"},
      {"uppercase-html-root", "", "pre",
       "<xsl:template match=\"/\"><HTML><body>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</body></HTML></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"leading-comment", "", "pre",
       "<xsl:template match=\"/\"><xsl:comment>c</xsl:comment><html><body>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"second-top-level-element-after-html", "", "pre",
       "<xsl:template match=\"/\"><html><body/></html>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"rvt-copy-of", "", "pre",
       "<xsl:variable name=\"v\"><pre><xsl:value-of select=\"/r/code\"/>"
       "</pre></xsl:variable>"
       "<xsl:template match=\"/\"><html><body>"
       "<xsl:copy-of select=\"$v\"/></body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"namespaced-listed-element", "xmlns:svg=\"http://www.w3.org/2000/svg\"",
       "svg:text",
       "<xsl:template match=\"/\"><html><body><svg:svg><svg:text>"
       "<xsl:value-of select=\"/r/code\"/></svg:text></svg:svg>"
       "</body></html></xsl:template>",
       "&lt;span id=\"inner\"&gt;sample&lt;/span&gt;", "<span id=\"inner\">"},
      {"script-rawtext-preserved", "", "script",
       "<xsl:template match=\"/\"><html><head>"
       "<script><xsl:value-of select=\"/r/js\"/></script>"
       "</head></html></xsl:template>",
       "<script>1 < 2 && 3 > 1</script>", "&lt;"},
      {"style-rawtext-preserved", "", "style",
       "<xsl:template match=\"/\"><html><head>"
       "<style><xsl:value-of select=\"/r/js\"/></style>"
       "</head></html></xsl:template>",
       "<style>1 < 2 && 3 > 1</style>", "&lt;"},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.name);
    const std::string implicit_xsl =
        std::string(
            "<xsl:stylesheet version=\"1.0\" "
            "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\" ") +
        tc.ns_decls + "><xsl:output cdata-section-elements=\"" +
        tc.cdata_elements + "\"/>" + tc.body + "</xsl:stylesheet>";
    const std::string explicit_html_xsl =
        std::string(
            "<xsl:stylesheet version=\"1.0\" "
            "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\" ") +
        tc.ns_decls + "><xsl:output method=\"html\" cdata-section-elements=\"" +
        tc.cdata_elements + "\"/>" + tc.body + "</xsl:stylesheet>";

    XsltTransformOutput implicit_out =
        RunLibxsltTransform(implicit_xsl, source_xml);
    XsltTransformOutput explicit_out =
        RunLibxsltTransform(explicit_html_xsl, source_xml);

    EXPECT_EQ(implicit_out.doc_type, XML_HTML_DOCUMENT_NODE);
    EXPECT_FALSE(implicit_out.has_cdata);
    EXPECT_EQ(implicit_out.serialized, explicit_out.serialized);
    EXPECT_NE(implicit_out.serialized.find(tc.expected_substring),
              std::string::npos);
    EXPECT_EQ(implicit_out.serialized.find(tc.forbidden_substring),
              std::string::npos);
  }
}

// https://crbug.com/581418287
TEST(XMLDocumentParserTest,
     XsltImplicitHtmlCdataSectionElementsDisableOutputEscapingFailSafe) {
  test::TaskEnvironment task_environment;
  const std::string source_xml = "<r><s>&lt;b&gt;bold&lt;/b&gt;</s></r>";

  // When a stylesheet omits method= and places a disable-output-escaping="yes"
  // node inside an element listed in cdata-section-elements, CDATA conversion
  // fails safe by escaping the listed element while leaving non-listed elements
  // unaffected.
  const std::string xsl =
      "<xsl:stylesheet version=\"1.0\" "
      "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
      "<xsl:output cdata-section-elements=\"pre\"/>"
      "<xsl:template match=\"/\"><html><body>"
      "<pre><xsl:value-of select=\"/r/s\" "
      "disable-output-escaping=\"yes\"/></pre>"
      "<div><xsl:value-of select=\"/r/s\" "
      "disable-output-escaping=\"yes\"/></div>"
      "</body></html></xsl:template>"
      "</xsl:stylesheet>";

  XsltTransformOutput out = RunLibxsltTransform(xsl, source_xml);
  EXPECT_EQ(out.doc_type, XML_HTML_DOCUMENT_NODE);
  EXPECT_FALSE(out.has_cdata);
  EXPECT_NE(out.serialized.find("<pre>&lt;b&gt;bold&lt;/b&gt;</pre>"),
            std::string::npos);
  EXPECT_NE(out.serialized.find("<div><b>bold</b></div>"), std::string::npos);
}

// https://crbug.com/581418287
TEST(XMLDocumentParserTest, XsltXmlCdataSectionElementsPreserved) {
  test::TaskEnvironment task_environment;
  const std::string source_xml =
      "<r><code>&lt;span id=\"inner\"&gt;sample&lt;/span&gt;</code></r>";

  const std::pair<const char*, const char*> kXmlCases[] = {
      {"explicit-xml-with-html-root",
       "<xsl:stylesheet version=\"1.0\" "
       "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
       "<xsl:output method=\"xml\" cdata-section-elements=\"pre\"/>"
       "<xsl:template match=\"/\"><html><body>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</body></html></xsl:template></xsl:stylesheet>"},
      {"implicit-xml-non-html-root",
       "<xsl:stylesheet version=\"1.0\" "
       "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
       "<xsl:output cdata-section-elements=\"pre\"/>"
       "<xsl:template match=\"/\"><doc>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</doc></xsl:template></xsl:stylesheet>"},
      {"implicit-xml-non-blank-text-before-html",
       "<xsl:stylesheet version=\"1.0\" "
       "xmlns:xsl=\"http://www.w3.org/1999/XSL/Transform\">"
       "<xsl:output cdata-section-elements=\"pre\"/>"
       "<xsl:template match=\"/\">prefix<html><body>"
       "<pre><xsl:value-of select=\"/r/code\"/></pre>"
       "</body></html></xsl:template></xsl:stylesheet>"},
  };

  for (const auto& [name, xsl] : kXmlCases) {
    SCOPED_TRACE(name);
    XsltTransformOutput out = RunLibxsltTransform(xsl, source_xml);
    EXPECT_EQ(out.doc_type, XML_DOCUMENT_NODE);
    EXPECT_TRUE(out.has_cdata);
    EXPECT_NE(
        out.serialized.find("<![CDATA[<span id=\"inner\">sample</span>]]>"),
        std::string::npos);
  }
}

TEST_P(XMLDocumentParserParameterizedTest, XMLDeclarationEncodingSyntax) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();

  ScopedXMLRustForNonXsltForTest scoped_non_xslt(GetParam());

  constexpr auto kInvalidInputs = std::to_array<std::string_view>({
      R"(<?xml version="1.0" encoding="UTF-8&quot;?&gt;&lt;a/&gt;"?><root/>)",
      R"(<?xml version="1.0" encoding='UTF-8"?><a/>'?><root/>)",
      R"(<?xml version="1.0" encoding="&#x55;TF-8"?><root/>)",
      R"(<?xml version="1.0" encoding="&#85;TF-8"?><root/>)",
      R"(<?xml version="&#x31;.0"?><root/>)",
      R"(<?xml version="&#49;.0" encoding="UTF-8"?><root/>)",
      R"(<?xml version="1.&#48;" encoding="UTF-8"?><root/>)",
      R"(<?xml version="1.0" standalone="&#x79;es"?><root/>)",
      R"(<?xml version="1.0" encoding="UTF-8" standalone="&#121;es"?><root/>)",
      R"(<?xml version="1.0" encoding='UTF-8" standalone="yes'?><root/>)",
      R"(<?xml version="1.0" encoding="'UTF-8"?><root/>)",
      R"(<?xml vencoding:ersion="1.0"?><root/>)",
      R"(<?xml version="1.0" ex:ncoding="ISO-8859-1"?><root/>)",
      R"(<?xml version="1.0" sencoding:tandalone="yes"?><root/>)",
      R"(<?xml version="1.0" encoding=""?><root/>)",
      R"(<?xml version="1.0" encoding="1UTF-8"?><root/>)",
      R"(<?xml version="1.0" encoding="-UTF-8"?><root/>)",
      R"(<?xml version="1.0" encoding="UTF 8"?><root/>)",
      R"(<?xml version="1.0" encoding="UTF-8 "?><root/>)",
      R"(<?xml version="1.0" encoding="UTF-8?>"?><root/>)",
      R"(<?xml version="1.0" encoding="UTF-8>"?><root/>)",
      "<?xml version=\"1.0\" encoding=\"\u00DCTF-8\"?><root/>",
  });

  for (std::string_view input : kInvalidInputs) {
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    doc.SetContent(String::FromUtf8(input));
    EXPECT_EQ(doc.UsingRustXmlParserForTesting(), GetParam()) << input;
    EXPECT_FALSE(doc.WellFormed()) << input;
    EXPECT_FALSE(doc.HasXMLDeclaration()) << input;
    ASSERT_TRUE(doc.documentElement()) << input;
    EXPECT_NE(doc.documentElement()->localName(), "root") << input;
    EXPECT_NE(doc.QuerySelector(AtomicString("parsererror")), nullptr) << input;
    EXPECT_TRUE(doc.xmlEncoding().empty()) << input;
    String serialized = CreateMarkup(&doc);
    EXPECT_EQ(serialized.find("<a/>"), kNotFound) << input;
  }

  struct ValidCase {
    std::string_view input;
    const char* expected_encoding;
    const char* expected_prefix;
  };
  constexpr auto kValidCases = std::to_array<ValidCase>({
      {R"(<?xml version="1.0" encoding="UTF-8"?><root/>)", "UTF-8",
       R"(<?xml version="1.0" encoding="UTF-8"?>)"},
      {R"(<?xml version='1.0' encoding='ISO-8859-1'?><root/>)", "ISO-8859-1",
       R"(<?xml version="1.0" encoding="ISO-8859-1"?>)"},
      {R"(<?xml version="1.0" encoding="windows-1251" standalone="yes"?><root/>)",
       "windows-1251",
       R"(<?xml version="1.0" encoding="windows-1251" standalone="yes"?>)"},
      {"<?xml\tversion=\"1.0\"\nencoding=\"windows-1251\"?>\n<root/>",
       "windows-1251", R"(<?xml version="1.0" encoding="windows-1251"?>)"},
      {R"(<?xml version="1.0" encoding="Shift_JIS"?><root/>)", "Shift_JIS",
       R"(<?xml version="1.0" encoding="Shift_JIS"?>)"},
      {R"(<?xml version="1.0" encoding="ISO-8859-1.1987"?><root/>)",
       "ISO-8859-1.1987",
       R"(<?xml version="1.0" encoding="ISO-8859-1.1987"?>)"},
      {R"(<?xml version="1.0" encoding="a0._-Z"?><root/>)", "a0._-Z",
       R"(<?xml version="1.0" encoding="a0._-Z"?>)"},
      {R"(<?xml version="1.0"?><root encoding="custom_value"/>)", nullptr,
       R"(<?xml version="1.0"?><root encoding="custom_value"/>)"},
  });

  for (const auto& test_case : kValidCases) {
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    doc.SetContent(String::FromUtf8(test_case.input));
    EXPECT_EQ(doc.UsingRustXmlParserForTesting(), GetParam())
        << test_case.input;
    EXPECT_TRUE(doc.WellFormed()) << test_case.input;
    EXPECT_TRUE(doc.HasXMLDeclaration()) << test_case.input;
    ASSERT_TRUE(doc.documentElement()) << test_case.input;
    EXPECT_EQ(doc.documentElement()->localName(), "root") << test_case.input;
    if (test_case.expected_encoding) {
      EXPECT_EQ(doc.xmlEncoding(), test_case.expected_encoding)
          << test_case.input;
    } else {
      EXPECT_TRUE(doc.xmlEncoding().empty()) << test_case.input;
    }
    String serialized = CreateMarkup(&doc);
    EXPECT_TRUE(serialized.starts_with(test_case.expected_prefix))
        << serialized;
  }
}

TEST_P(XMLDocumentParserParameterizedTest, XMLDeclarationEncodingChunked) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  ScopedXMLRustForNonXsltForTest scoped_non_xslt(GetParam());

  auto parse_chunks = [&](const auto& chunks, const char* expected_encoding) {
    SCOPED_TRACE(chunks.front());
    auto& doc =
        *Document::CreateForTest(execution_context.GetExecutionContext());
    doc.open();
    ScriptableDocumentParser* parser = doc.GetScriptableDocumentParser();
    ASSERT_TRUE(parser);
    EXPECT_EQ(doc.UsingRustXmlParserForTesting(), GetParam());
    for (std::string_view chunk : chunks) {
      parser->Append(String::FromUtf8(chunk));
    }
    parser->Finish();
    if (expected_encoding) {
      EXPECT_TRUE(parser->WellFormed());
      EXPECT_TRUE(doc.HasXMLDeclaration());
      EXPECT_EQ(doc.xmlEncoding(), expected_encoding);
      ASSERT_TRUE(doc.documentElement());
      EXPECT_EQ(doc.documentElement()->localName(), "root");
    } else {
      EXPECT_FALSE(parser->WellFormed());
      EXPECT_FALSE(doc.HasXMLDeclaration());
      EXPECT_TRUE(doc.xmlEncoding().empty());
    }
  };

  parse_chunks(std::to_array<std::string_view>({
                   R"(<?xml version="1.0" encoding="UTF-)",
                   R"(8&quot;?&gt;"?><root/>)",
               }),
               /*expected_encoding=*/nullptr);
  parse_chunks(std::to_array<std::string_view>({
                   R"(<?xml version="1.&#48;" standalone="&#121;es")",
                   "?><root/>",
               }),
               /*expected_encoding=*/nullptr);
  parse_chunks(std::to_array<std::string_view>({
                   R"(<?xml version="1.0" encoding="windows-)",
                   R"(1251"?)",
                   "><root/>",
               }),
               "windows-1251");
  parse_chunks(std::to_array<std::string_view>({
                   "\uFEFF<?xml\tversion=\"1.0\"\r\n",
                   R"(encoding="ISO-8859-1"?)",
                   "><root/>",
               }),
               "ISO-8859-1");
}

TEST(XMLDocumentParserTest, XMLDeclarationEncodingSerializationInvariant) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());
  doc.SetContent("<root/>");
  doc.SetHasXMLDeclaration(true);

  constexpr auto kInvalidEncodings = std::to_array<std::string_view>({
      R"(UTF-8"?><a/>)",
      "UTF 8",
      "1UTF-8",
      "-UTF-8",
      R"(UTF-8")",
      "UTF-8>",
  });

  for (std::string_view encoding : kInvalidEncodings) {
    doc.SetXMLEncoding(String::FromUtf8(encoding));
    EXPECT_TRUE(doc.xmlEncoding().empty()) << encoding;
    String serialized = CreateMarkup(&doc);
    EXPECT_EQ(serialized, "<?xml version=\"1.0\"?><root/>") << encoding;
  }

  doc.SetXMLEncoding("windows-1251");
  EXPECT_EQ(doc.xmlEncoding(), "windows-1251");
  EXPECT_EQ(CreateMarkup(&doc),
            "<?xml version=\"1.0\" encoding=\"windows-1251\"?><root/>");
}

TEST(XMLDocumentParserTest, XMLDeclarationEncodingStartDocumentBoundary) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  execution_context.GetExecutionContext().SetUpSecurityContextForTesting();
  ScopedXMLParsingRustForTest scoped_rust(true);

  auto& doc = *Document::CreateForTest(execution_context.GetExecutionContext());
  auto* parser = MakeGarbageCollected<XMLDocumentParserRs>(doc, nullptr);

  parser->StartDocument("1.0", R"(UTF-8"?><a/>)",
                        xml_ffi::StandaloneInfo::kStandaloneYes);

  EXPECT_FALSE(parser->WellFormed());
  EXPECT_FALSE(doc.HasXMLDeclaration());
  EXPECT_TRUE(doc.xmlEncoding().empty());
  EXPECT_FALSE(doc.xmlStandalone());
  EXPECT_EQ(doc.XmlStandaloneStatus(), Document::kStandaloneUnspecified);
}

TEST(XMLDocumentParserTest, XsltEmptyUnionPatternRejected) {
  test::TaskEnvironment task_environment;

  auto parse_stylesheet = [](const char* xsl_source) -> xsltStylesheetPtr {
    xmlDocPtr doc =
        xmlReadMemory(xsl_source, static_cast<int>(strlen(xsl_source)),
                      "http://example.com/test.xsl", nullptr, 0);
    if (!doc) {
      return nullptr;
    }
    xsltStylesheetPtr sheet = xsltParseStylesheetDoc(doc);
    if (!sheet) {
      xmlFreeDoc(doc);
    }
    return sheet;
  };

  // Empty union alternatives in xsl:template match attributes must fail
  // stylesheet compilation.
  EXPECT_EQ(nullptr,
            parse_stylesheet("<xsl:stylesheet version='1.0' "
                             "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                             "<xsl:template match='*/*||'/><xsl:template "
                             "match='*[1][1]'><o/></xsl:template>"
                             "</xsl:stylesheet>"));
  EXPECT_EQ(nullptr,
            parse_stylesheet("<xsl:stylesheet version='1.0' "
                             "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                             "<xsl:template match='a|'/>"
                             "</xsl:stylesheet>"));
  EXPECT_EQ(nullptr,
            parse_stylesheet("<xsl:stylesheet version='1.0' "
                             "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                             "<xsl:template match='a | '/>"
                             "</xsl:stylesheet>"));
  EXPECT_EQ(nullptr,
            parse_stylesheet("<xsl:stylesheet version='1.0' "
                             "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                             "<xsl:template match='|a'/>"
                             "</xsl:stylesheet>"));

  // Empty union alternatives in xsl:number count/from attributes must also
  // fail stylesheet compilation.
  EXPECT_EQ(nullptr, parse_stylesheet(
                         "<xsl:stylesheet version='1.0' "
                         "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                         "<xsl:template match='/'><xsl:number count='*/*||'/>"
                         "</xsl:template></xsl:stylesheet>"));
  EXPECT_EQ(nullptr, parse_stylesheet(
                         "<xsl:stylesheet version='1.0' "
                         "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
                         "<xsl:template match='/'><xsl:number from='*/*||'/>"
                         "</xsl:template></xsl:stylesheet>"));

  // Verify that failed pattern compilation increments style->errors and
  // restores style->extrasNr.
  xmlDocPtr doc =
      xmlReadMemory("<root/>", 7, "http://example.com/doc.xml", nullptr, 0);
  ASSERT_NE(nullptr, doc);
  xsltStylesheetPtr style = xsltNewStylesheet();
  ASSERT_NE(nullptr, style);
  EXPECT_EQ(0, style->extrasNr);
  EXPECT_EQ(0, style->errors);

  xsltCompMatchPtr pat =
      xsltCompilePattern(reinterpret_cast<const xmlChar*>("*/*||"), doc,
                         xmlDocGetRootElement(doc), style, nullptr);
  EXPECT_EQ(nullptr, pat);
  EXPECT_GT(style->errors, 0);
  EXPECT_EQ(0, style->extrasNr);

  style->errors = 0;
  pat = xsltCompilePattern(reinterpret_cast<const xmlChar*>("*/*|"), doc,
                           xmlDocGetRootElement(doc), style, nullptr);
  EXPECT_EQ(nullptr, pat);
  EXPECT_GT(style->errors, 0);
  EXPECT_EQ(0, style->extrasNr);

  xsltTransformContextPtr ctxt = xsltNewTransformContext(style, doc);
  ASSERT_NE(nullptr, ctxt);
  EXPECT_EQ(0, ctxt->extrasNr);
  pat = xsltCompilePattern(reinterpret_cast<const xmlChar*>("*/*||"), doc,
                           xmlDocGetRootElement(doc), style, ctxt);
  EXPECT_EQ(nullptr, pat);
  EXPECT_EQ(0, ctxt->extrasNr);
  xsltFreeTransformContext(ctxt);

  xsltFreeStylesheet(style);

  // Standalone pattern compilation without a stylesheet or transform context
  // must continue to succeed.
  xsltCompMatchPtr standalone_pat =
      xsltCompilePattern(reinterpret_cast<const xmlChar*>("*/*"), doc,
                         xmlDocGetRootElement(doc), nullptr, nullptr);
  ASSERT_NE(nullptr, standalone_pat);
  xsltFreeCompMatchList(standalone_pat);

  // Positive check: valid union patterns and predicates compile and transform.
  xsltStylesheetPtr valid_sheet = parse_stylesheet(
      "<xsl:stylesheet version='1.0' "
      "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>"
      "<xsl:template match='root | item'><xsl:number count='root | item'/>"
      "</xsl:template>"
      "<xsl:template match='*[1][1]'><o/></xsl:template>"
      "</xsl:stylesheet>");
  ASSERT_NE(nullptr, valid_sheet);
  EXPECT_EQ(0, valid_sheet->errors);
  EXPECT_GT(valid_sheet->extrasNr, 0);

  xmlDocPtr res = xsltApplyStylesheet(valid_sheet, doc, nullptr);
  EXPECT_NE(nullptr, res);
  if (res) {
    xmlFreeDoc(res);
  }
  xsltFreeStylesheet(valid_sheet);
  xmlFreeDoc(doc);
}

TEST(XMLDocumentParserTest, XsltExtraAllocationBounds) {
  test::TaskEnvironment task_environment;
  constexpr int kMaxExtras =
      static_cast<int>(INT_MAX / sizeof(xsltRuntimeExtra)) - 100;

  xmlDocPtr doc =
      xmlReadMemory("<root/>", 7, "http://example.com/doc.xml", nullptr, 0);
  ASSERT_NE(nullptr, doc);
  xsltStylesheetPtr style = xsltNewStylesheet();
  ASSERT_NE(nullptr, style);

  // One slot below the limit should succeed.
  style->extrasNr = kMaxExtras - 1;
  EXPECT_EQ(kMaxExtras - 1, xsltAllocateExtra(style));
  EXPECT_EQ(kMaxExtras, style->extrasNr);
  EXPECT_EQ(0, style->errors);

  // Allocating at the limit must fail without overflowing extrasNr.
  EXPECT_EQ(-1, xsltAllocateExtra(style));
  EXPECT_EQ(kMaxExtras, style->extrasNr);
  EXPECT_GT(style->errors, 0);

  // Compiling a pattern when insufficient extra slots remain must fail,
  // report an error, and roll back style->extrasNr.
  style->errors = 0;
  style->extrasNr = kMaxExtras - 1;
  xsltCompMatchPtr pat =
      xsltCompilePattern(reinterpret_cast<const xmlChar*>("*/*"), doc,
                         xmlDocGetRootElement(doc), style, nullptr);
  EXPECT_EQ(nullptr, pat);
  EXPECT_GT(style->errors, 0);
  EXPECT_EQ(kMaxExtras - 1, style->extrasNr);

  // Transform context creation must reject out-of-range extrasNr values.
  style->extrasNr = static_cast<int>(INT_MAX / sizeof(xsltRuntimeExtra)) - 19;
  EXPECT_EQ(nullptr, xsltNewTransformContext(style, doc));
  style->extrasNr = -1;
  EXPECT_EQ(nullptr, xsltNewTransformContext(style, doc));

  style->extrasNr = 0;
  xsltFreeStylesheet(style);
  xmlFreeDoc(doc);
}

}  // namespace blink
