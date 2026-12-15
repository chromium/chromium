// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/xml/xslt_processor.h"

#include <libxml/tree.h>

#include <memory>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_supported_type.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/xml/dom_parser.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

class XSLTProcessorTest : public PageTestBase {
 protected:
  Document* ParseXML(const String& xml) {
    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    return DOMParser::Create(script_state)
        ->ParseFromStringWithoutTrustedTypes(
            xml, V8SupportedType(V8SupportedType::Enum::kApplicationXml));
  }

  DocumentFragment* Transform(const String& xml,
                              const String& body,
                              Document* output_doc = nullptr,
                              const String& top_level = g_empty_string,
                              const String& param_name = String(),
                              const String& param_value = String()) {
    String xsl =
        StrCat({"<xsl:stylesheet version='1.0' "
                "xmlns:xsl='http://www.w3.org/1999/XSL/Transform'>",
                top_level, "<xsl:template match='/'>", body,
                "</xsl:template></xsl:stylesheet>"});
    auto* processor = XSLTProcessor::Create(GetDocument(), ASSERT_NO_EXCEPTION);
    processor->importStylesheet(ParseXML(xsl));
    if (!param_name.IsNull()) {
      processor->setParameter(g_empty_string, param_name, param_value);
    }
    return processor->transformToFragment(
        ParseXML(xml), output_doc ? output_doc : &GetDocument());
  }

 private:
  ScopedXSLTForTest xslt_enabled_{true};
};

// crbug.com/581416036
TEST_F(XSLTProcessorTest, KillSwitchTogglesDirectDOM) {
  constexpr char kXml[] =
      "<r>a{}&lt;/style&gt;&lt;script&gt;1&lt;/script&gt;</r>";
  constexpr char kBody[] = "<style><xsl:value-of select='/r'/></style>";

  DocumentFragment* direct = Transform(kXml, kBody);
  ASSERT_NE(direct, nullptr);
  Element* style = direct->QuerySelector(AtomicString("style"));
  ASSERT_NE(style, nullptr);
  EXPECT_EQ(style->textContent(), "a{}</style><script>1</script>");
  EXPECT_EQ(direct->QuerySelector(AtomicString("script")), nullptr);

  ScopedXSLTTransformToFragmentDirectDOMForTest off(false);
  DocumentFragment* legacy = Transform(kXml, kBody);
  ASSERT_NE(legacy, nullptr);
  EXPECT_NE(legacy->QuerySelector(AtomicString("script")), nullptr);
}

TEST_F(XSLTProcessorTest, InactiveOutputDocWithTemplate) {
  Persistent<Document> inactive_doc;
  {
    auto detached_page = std::make_unique<DummyPageHolder>();
    inactive_doc = &detached_page->GetDocument();
  }
  DocumentFragment* fragment =
      Transform("<r/>", "<template><div/></template><p>ok</p>", inactive_doc);
  ASSERT_NE(fragment, nullptr);
  auto* tmpl = DynamicTo<HTMLTemplateElement>(
      fragment->QuerySelector(AtomicString("template")));
  ASSERT_NE(tmpl, nullptr);
  EXPECT_EQ(tmpl->content(), nullptr);
  Element* paragraph = fragment->QuerySelector(AtomicString("p"));
  ASSERT_NE(paragraph, nullptr);
  EXPECT_EQ(paragraph->textContent(), "ok");
}

TEST_F(XSLTProcessorTest, UnpairedSurrogateParameter) {
  constexpr UChar kSurrogate = 0xD800;
  DocumentFragment* fragment = Transform(
      "<r/>", "<div><xsl:value-of select='$p'/></div>", nullptr,
      "<xsl:param name='p'/>", "p", String(base::span_from_ref(kSurrogate)));
  ASSERT_NE(fragment, nullptr);
  Element* div = fragment->QuerySelector(AtomicString("div"));
  ASSERT_NE(div, nullptr);
  EXPECT_EQ(div->textContent(), String(u"\uFFFD\uFFFD\uFFFD"));
}

TEST_F(XSLTProcessorTest, DepthLimit) {
  using ScopedXMLDoc = std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)>;
  auto MakeNested = [](size_t depth) {
    ScopedXMLDoc doc(xmlNewDoc(BAD_CAST "1.0"), &xmlFreeDoc);
    xmlNodePtr parent = nullptr;
    for (size_t i = 0; i < depth; ++i) {
      xmlNodePtr node = xmlNewNode(nullptr, BAD_CAST "div");
      parent ? xmlAddChild(parent, node)
             : xmlDocSetRootElement(doc.get(), node);
      parent = node;
    }
    xmlAddChild(parent, xmlNewText(BAD_CAST "leaf"));
    return doc;
  };

  DocumentFragment* at_limit = XSLTProcessor::BuildFragmentFromXMLDoc(
      MakeNested(4).get(), GetDocument(), /*max_depth=*/4);
  ASSERT_NE(at_limit, nullptr);
  EXPECT_EQ(at_limit->textContent(), "leaf");
  EXPECT_EQ(XSLTProcessor::BuildFragmentFromXMLDoc(
                MakeNested(5).get(), GetDocument(), /*max_depth=*/4),
            nullptr);
}

}  // namespace blink
