/*
 * This file is part of the XSL implementation.
 *
 * Copyright (C) 2004, 2007, 2008 Apple, Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_XML_XSLT_PROCESSOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_XML_XSLT_PROCESSOR_H_

#include <libxml/parserInternals.h>
#include <libxslt/documents.h>

#include <cstddef>
#include <memory>
#include <optional>

#include "base/gtest_prod_util.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_feature_forward.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/xml/xsl_style_sheet.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"

namespace blink {

class LocalFrame;
class Document;
class DocumentFragment;

class CORE_EXPORT XSLTProcessor final : public ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  using PassKey = base::PassKey<XSLTProcessor>;
  static XSLTProcessor* Create(
      Document& document,
      ExceptionState& exception_state,
      WebFeature feature = WebFeature::kXSLTProcessor) {
    return MakeGarbageCollected<XSLTProcessor>(
        XSLTProcessor::PassKey(), document, feature, exception_state);
  }
  XSLTProcessor(PassKey, Document&, WebFeature, ExceptionState&);
  ~XSLTProcessor() override;

  static void ReportXSLTDisabled(Document& document,
                                 ExceptionState* exception_state);

  static bool IsXSLTEnabled(const ExecutionContext* context);

  void SetXSLStyleSheet(XSLStyleSheet* style_sheet) {
    stylesheet_ = style_sheet;
  }
  bool TransformToString(Node* source,
                         String& result_mime_type,
                         String& result_string,
                         String& result_encoding);
  Document* CreateDocumentFromSource(const String& source,
                                     const String& source_encoding,
                                     const String& source_mime_type,
                                     Node* source_node,
                                     LocalFrame*);

  // DOM methods
  void importStylesheet(Node* style) { stylesheet_root_node_ = style; }
  DocumentFragment* transformToFragment(Node* source, Document* ouput_doc);
  Document* transformToDocument(Node* source);

  void setParameter(const String& namespace_uri,
                    const String& local_name,
                    const String& value);
  String getParameter(const String& namespace_uri,
                      const String& local_name) const;
  void removeParameter(const String& namespace_uri, const String& local_name);
  void clearParameters() { parameters_.clear(); }

  void reset();

  static void ParseErrorFunc(void* user_data, const xmlError*);
  static void GenericErrorFunc(void* user_data, const char* msg, ...);

  // Only for libXSLT callbacks
  XSLStyleSheet* XslStylesheet() const { return stylesheet_.Get(); }

  typedef HashMap<String, String> ParameterMap;

  void Trace(Visitor*) const override;

 private:
  struct TransformResult {
    STACK_ALLOCATED();

   public:
    struct StylesheetDeleter {
      void operator()(xsltStylesheetPtr stylesheet) const {
        xsltFreeStylesheet(stylesheet);
      }
    };
    struct DocDeleter {
      void operator()(xmlDocPtr doc) const { xmlFreeDoc(doc); }
    };

    // `sheet` must be declared before `result_doc` so `result_doc` is freed
    // before `sheet` (members are destroyed in reverse declaration order).
    std::unique_ptr<xsltStylesheet, StylesheetDeleter> sheet;
    std::unique_ptr<xmlDoc, DocDeleter> result_doc;
    bool has_declared_method = false;
  };

  FRIEND_TEST_ALL_PREFIXES(XSLTProcessorTest, DepthLimit);

  static DocumentFragment* BuildFragmentFromXMLDoc(xmlDocPtr result_doc,
                                                   Document& output_doc,
                                                   size_t max_depth);

  // Compiles the stylesheet and applies it to `source_node` (must be non-null).
  // If `force_html_output` is true and the stylesheet has no explicit output
  // method, forces HTML output for the transform. Returns std::nullopt on
  // failure.
  std::optional<TransformResult> ApplyStylesheet(Node* source_node,
                                                 bool force_html_output);

  // Applies the stylesheet to `source_node` and builds a DocumentFragment owned
  // by `output_doc`. Uses the direct DOM builder when no output method is
  // declared and HTML output applies; otherwise falls back to serializing and
  // re-parsing. Returns nullptr on transform or depth-limit failure.
  DocumentFragment* TransformToFragmentDirectDOM(Node* source_node,
                                                 Document& output_doc);

  Member<XSLStyleSheet> stylesheet_;
  Member<Node> stylesheet_root_node_;
  Member<Document> document_;
  ParameterMap parameters_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_XML_XSLT_PROCESSOR_H_
