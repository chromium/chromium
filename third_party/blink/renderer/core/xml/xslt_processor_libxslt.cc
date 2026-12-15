/*
 * This file is part of the XSL implementation.
 *
 * Copyright (C) 2004, 2005, 2006, 2007, 2008 Apple, Inc. All rights reserved.
 * Copyright (C) 2005, 2006 Alexey Proskuryakov <ap@webkit.org>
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
 */

#include <libxml/HTMLtree.h>
#include <libxml/xmlstring.h>
#include <libxslt/imports.h>
#include <libxslt/security.h>
#include <libxslt/variables.h>
#include <libxslt/xsltutils.h>

#include <memory>
#include <optional>
#include <string_view>

#include "base/check_op.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/numerics/checked_math.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/comment.h"
#include "third_party/blink/renderer/core/dom/create_element_flags.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/qualified_name.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/transform_source.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/frame/frame_console.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_table_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_options.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/xml/parser/xml_document_parser.h"
#include "third_party/blink/renderer/core/xml/parser/xml_document_parser_scope.h"
#include "third_party/blink/renderer/core/xml/xsl_style_sheet.h"
#include "third_party/blink/renderer/core/xml/xslt_extensions.h"
#include "third_party/blink/renderer/core/xml/xslt_processor.h"
#include "third_party/blink/renderer/core/xml/xslt_unicode_sort.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_error.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/text_encoding.h"
#include "third_party/blink/renderer/platform/wtf/text/utf8.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace {

constexpr int kDoubleXsltMaxVars = 30000;

}  // namespace

namespace blink {

// One open level on the iterative direct-DOM builder stack.
// `parent` is the ContainerNode receiving child nodes (e.g., an element,
// DocumentFragment, or `<template>` content fragment); `element_to_finish` is
// the element whose FinishParsingChildren() runs when this level pops (null for
// the root fragment and skipped <html>/<head>/<body> wrappers); `active_tbody`
// tracks an implicit <tbody> opened for direct <tr> children of an HTMLTable.
struct DirectDOMFrame {
  DISALLOW_NEW();

  void Trace(Visitor* visitor) const {
    visitor->Trace(parent);
    visitor->Trace(element_to_finish);
    visitor->Trace(active_tbody);
  }

  Member<ContainerNode> parent;
  Member<Element> element_to_finish;
  Member<Element> active_tbody;
};

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(blink::DirectDOMFrame)

namespace blink {

void XSLTProcessor::GenericErrorFunc(void*, const char*, ...) {
  // It would be nice to do something with this error message.
}

void XSLTProcessor::ParseErrorFunc(void* user_data, const xmlError* error) {
  FrameConsole* console = static_cast<FrameConsole*>(user_data);
  if (!console)
    return;

  mojom::ConsoleMessageLevel level;
  switch (error->level) {
    case XML_ERR_NONE:
      level = mojom::ConsoleMessageLevel::kVerbose;
      break;
    case XML_ERR_WARNING:
      level = mojom::ConsoleMessageLevel::kWarning;
      break;
    case XML_ERR_ERROR:
    case XML_ERR_FATAL:
    default:
      level = mojom::ConsoleMessageLevel::kError;
      break;
  }

  console->AddMessage(MakeGarbageCollected<ConsoleMessage>(
      mojom::ConsoleMessageSource::kXml, level, error->message,
      MakeGarbageCollected<SourceLocation>(error->file, String(), error->line,
                                           0, nullptr)));
}

// FIXME: There seems to be no way to control the ctxt pointer for loading here,
// thus we have globals.
static XSLTProcessor* g_global_processor = nullptr;
static ResourceFetcher* g_global_resource_fetcher = nullptr;

static xmlDocPtr DocLoaderFunc(const xmlChar* uri,
                               xmlDictPtr,
                               int options,
                               void* ctxt,
                               xsltLoadType type) {
  if (!g_global_processor)
    return nullptr;

  switch (type) {
    case XSLT_LOAD_DOCUMENT: {
      XMLDocumentParserScope scope(
          g_global_processor->XslStylesheet()->OwnerDocument());

      xsltTransformContextPtr context = (xsltTransformContextPtr)ctxt;
      xmlChar* base = xmlNodeGetBase(context->document->doc, context->node);
      KURL url(KURL(reinterpret_cast<const char*>(base)),
               reinterpret_cast<const char*>(uri));
      xmlFree(base);

      ResourceLoaderOptions fetch_options(nullptr /* world */);
      fetch_options.initiator_info.name = fetch_initiator_type_names::kXml;
      FetchParameters params(ResourceRequest(url), fetch_options);
      params.MutableResourceRequest().SetMode(
          network::mojom::RequestMode::kSameOrigin);
      Resource* resource =
          RawResource::FetchSynchronously(params, g_global_resource_fetcher);
      if (!g_global_processor)
        return nullptr;
      scoped_refptr<const SharedBuffer> data = resource->ResourceBuffer();
      if (!data)
        return nullptr;

      FrameConsole* console = nullptr;
      LocalFrame* frame =
          g_global_processor->XslStylesheet()->OwnerDocument()->GetFrame();
      if (frame)
        console = &frame->Console();
      xmlSetStructuredErrorFunc(console, XSLTProcessor::ParseErrorFunc);
      xmlSetGenericErrorFunc(console, XSLTProcessor::GenericErrorFunc);

      xmlDocPtr doc = nullptr;

      // We don't specify an encoding here. Neither Gecko nor WinIE respects
      // the encoding specified in the HTTP headers.
      xmlParserCtxtPtr ctx = xmlCreatePushParserCtxt(
          nullptr, nullptr, nullptr, 0, reinterpret_cast<const char*>(uri));
      if (ctx && !xmlCtxtUseOptions(ctx, options)) {
        size_t offset = 0;
        for (const auto& span : *data) {
          bool final_chunk = offset + span.size() == data->size();
          // Stop parsing chunks if xmlParseChunk returns an error.
          if (xmlParseChunk(ctx, span.data(), static_cast<int>(span.size()),
                            final_chunk))
            break;
          offset += span.size();
        }

        if (ctx->wellFormed)
          doc = ctx->myDoc;
      }

      xmlFreeParserCtxt(ctx);
      xmlSetStructuredErrorFunc(nullptr, nullptr);
      xmlSetGenericErrorFunc(nullptr, nullptr);

      return doc;
    }
    case XSLT_LOAD_STYLESHEET:
      return g_global_processor->XslStylesheet()->LocateStylesheetSubResource(
          ((xsltStylesheetPtr)ctxt)->doc, uri);
    default:
      break;
  }

  return nullptr;
}

static inline void SetXSLTLoadCallBack(xsltDocLoaderFunc func,
                                       XSLTProcessor* processor,
                                       ResourceFetcher* fetcher) {
  xsltSetLoaderFunc(func);
  g_global_processor = processor;
  g_global_resource_fetcher = fetcher;
}

static int WriteToStringBuilder(void* context, const char* buffer, int len) {
  if (!len)
    return 0;

  // SAFETY: libxslt provides `len` bytes pointed to by `buffer`.
  auto source_buffer = UNSAFE_BUFFERS(
      base::span(base::unchecked, buffer, base::checked_cast<size_t>(len)));

  StringBuffer<UChar> string_buffer(len);
  unicode::ConversionResult result = unicode::ConvertUtf8ToUtf16(
      base::as_bytes(source_buffer), string_buffer.Span());
  CHECK(result.IsSuccess() || result.status == unicode::kSourceExhausted);

  StringBuilder& result_output = *static_cast<StringBuilder*>(context);
  result_output.Append(result.converted);
  return base::checked_cast<int>(result.consumed);
}

static bool SaveResultToString(xmlDocPtr result_doc,
                               xsltStylesheetPtr sheet,
                               String& result_string) {
  xmlOutputBufferPtr output_buf = xmlAllocOutputBuffer(nullptr);
  if (!output_buf)
    return false;

  StringBuilder result_builder;
  output_buf->context = &result_builder;
  output_buf->writecallback = WriteToStringBuilder;

  int retval = xsltSaveResultTo(output_buf, result_doc, sheet);
  xmlOutputBufferClose(output_buf);
  if (retval < 0)
    return false;

  // Workaround for <http://bugzilla.gnome.org/show_bug.cgi?id=495668>:
  // libxslt appends an extra line feed to the result.
  if (result_builder.length() > 0 &&
      result_builder[result_builder.length() - 1] == '\n')
    result_builder.Resize(result_builder.length() - 1);

  result_string = result_builder.ReleaseString();

  return true;
}

static char* AllocateParameterValue(const String& value) {
  StringUtf8Adaptor utf8(value);
  auto parameter_value = base::HeapArray<char>::Uninit(
      base::CheckAdd(utf8.size(), 1u).ValueOrDie());
  parameter_value.copy_prefix_from(base::span(utf8));
  parameter_value[utf8.size()] = '\0';
  return std::move(parameter_value).leak().data();
}

static Vector<char*> XsltParamArrayFromParameterMap(
    XSLTProcessor::ParameterMap& parameters) {
  if (parameters.empty())
    return {};

  base::CheckedNumeric<wtf_size_t> size = parameters.size();
  size *= 2;
  ++size;

  Vector<char*> parameter_array(size.ValueOrDie());

  unsigned index = 0;
  for (auto& parameter : parameters) {
    parameter_array[index++] = AllocateParameterValue(parameter.key);
    parameter_array[index++] = AllocateParameterValue(parameter.value);
  }
  parameter_array[index] = nullptr;
  return parameter_array;
}

static void FreeXsltParamArray(Vector<char*>& params) {
  if (params.empty()) {
    return;
  }

  for (auto& param : params) {
    base::HeapArray<char>::DeleteLeakedData(param);
  }
  params.clear();
}

static xsltStylesheetPtr XsltStylesheetPointer(
    Document* document,
    Member<XSLStyleSheet>& cached_stylesheet,
    Node* stylesheet_root_node) {
  if (!cached_stylesheet && stylesheet_root_node) {
    // When using importStylesheet, we will use the given document as the
    // imported stylesheet's owner.
    cached_stylesheet = MakeGarbageCollected<XSLStyleSheet>(
        stylesheet_root_node->parentNode()
            ? &stylesheet_root_node->parentNode()->GetDocument()
            : document,
        stylesheet_root_node,
        stylesheet_root_node->GetDocument().Url().GetString(),
        stylesheet_root_node->GetDocument().Url(),
        false);  // FIXME: Should we use baseURL here?

    // According to Mozilla documentation, the node must be a Document node,
    // an xsl:stylesheet or xsl:transform element. But we just use text
    // content regardless of node type.
    cached_stylesheet->ParseString(CreateMarkup(stylesheet_root_node));
  }

  if (!cached_stylesheet || !cached_stylesheet->GetDocument())
    return nullptr;

  return cached_stylesheet->CompileStyleSheet();
}

static inline xmlDocPtr XmlDocPtrFromNode(Node* source_node,
                                          bool& should_delete) {
  Document* owner_document = &source_node->GetDocument();
  bool source_is_document = (source_node == owner_document);

  xmlDocPtr source_doc = nullptr;
  if (source_is_document && owner_document->GetTransformSource())
    source_doc =
        (xmlDocPtr)owner_document->GetTransformSource()->PlatformSource();
  if (!source_doc) {
    source_doc = (xmlDocPtr)XmlDocPtrForString(
        owner_document, CreateMarkup(source_node),
        source_is_document ? owner_document->Url().GetString() : String());
    should_delete = source_doc;
  }
  return source_doc;
}

static inline String ResultMIMEType(xmlDocPtr result_doc,
                                    xsltStylesheetPtr sheet) {
  // There are three types of output we need to be able to deal with:
  // HTML (create an HTML document), XML (create an XML document),
  // and text (wrap in a <pre> and create an XML document).

  const xmlChar* result_type = nullptr;
  XSLT_GET_IMPORT_PTR(result_type, sheet, method);
  if (!result_type && result_doc->type == XML_HTML_DOCUMENT_NODE)
    result_type = (const xmlChar*)"html";

  if (xmlStrEqual(result_type, (const xmlChar*)"html"))
    return "text/html";
  if (xmlStrEqual(result_type, (const xmlChar*)"text"))
    return "text/plain";

  return "application/xml";
}

namespace {

String XMLCharToString(const xmlChar* str) {
  if (!str || !str[0]) {
    return g_empty_string;
  }
  std::string_view sv(reinterpret_cast<const char*>(str));
  auto bytes = base::as_bytes(base::span<const char>(sv));
  String result = String::FromUtf8(bytes);
  if (!result.IsNull()) {
    return result;
  }
  return Utf8Encoding().Decode(bytes);
}

AtomicString XMLCharToAtomicString(const xmlChar* str) {
  if (!str || !str[0]) {
    return g_empty_atom;
  }
  return AtomicString(XMLCharToString(str));
}

bool IsInertTextContainerTag(const QualifiedName& q_name,
                             bool scripting_enabled) {
  if (q_name.NamespaceURI() != html_names::xhtmlNamespaceURI) {
    return false;
  }
  return q_name.Matches(html_names::kStyleTag) ||
         q_name.Matches(html_names::kScriptTag) ||
         q_name.Matches(html_names::kTitleTag) ||
         q_name.Matches(html_names::kTextareaTag) ||
         q_name.Matches(html_names::kXmpTag) ||
         q_name.Matches(html_names::kIFrameTag) ||
         q_name.Matches(html_names::kNoembedTag) ||
         q_name.Matches(html_names::kNoframesTag) ||
         q_name.Matches(html_names::kPlaintextTag) ||
         (scripting_enabled && q_name.Matches(html_names::kNoscriptTag));
}

String SerializeChildrenAsHTMLText(xmlDocPtr result_doc,
                                   xmlNodePtr parent_node) {
  xmlNodePtr first = parent_node->children;
  if (first && !first->next &&
      (first->type == XML_TEXT_NODE || first->type == XML_CDATA_SECTION_NODE)) {
    return XMLCharToString(first->content);
  }

  StringBuilder builder;
  for (xmlNodePtr child = parent_node->children; child; child = child->next) {
    switch (child->type) {
      case XML_TEXT_NODE:
      case XML_CDATA_SECTION_NODE:
        builder.Append(XMLCharToString(child->content));
        break;
      default: {
        xmlOutputBufferPtr buf = xmlAllocOutputBuffer(nullptr);
        if (!buf) {
          break;
        }
        htmlNodeDumpFormatOutput(buf, result_doc, child, /*encoding=*/nullptr,
                                 /*format=*/0);
        builder.Append(XMLCharToString(xmlOutputBufferGetContent(buf)));
        xmlOutputBufferClose(buf);
        break;
      }
    }
  }
  return builder.ReleaseString();
}

Vector<Attribute, kAttributePrealloc> CollectAttributes(
    xmlDocPtr result_doc,
    xmlNodePtr element_node,
    const AtomicString& element_ns_uri,
    AtomicString& out_is) {
  Vector<Attribute, kAttributePrealloc> attributes;
  HashSet<QualifiedName> seen_attrs;
  const bool check_duplicates =
      element_node->properties && element_node->properties->next;

  for (xmlAttrPtr attr = element_node->properties; attr; attr = attr->next) {
    if (!attr->name || !attr->name[0]) {
      continue;
    }
    AtomicString raw_attr_name = XMLCharToAtomicString(attr->name);
    AtomicString attr_uri = g_null_atom;
    AtomicString attr_q_name;
    if (attr->ns && attr->ns->href && attr->ns->href[0]) {
      attr_uri = XMLCharToAtomicString(attr->ns->href);
      if (attr->ns->prefix && attr->ns->prefix[0]) {
        AtomicString attr_prefix = XMLCharToAtomicString(attr->ns->prefix);
        attr_q_name = AtomicString(StrCat({attr_prefix, ":", raw_attr_name}));
      } else {
        attr_q_name = raw_attr_name;
      }
    } else {
      if (element_ns_uri == html_names::xhtmlNamespaceURI &&
          !raw_attr_name.GetString().ContainsNoAsciiUpper()) {
        raw_attr_name = AtomicString(raw_attr_name.GetString().ToAsciiLower());
      }
      attr_q_name = raw_attr_name;
    }

    std::optional<QualifiedName> parsed_name =
        Element::ParseAttributeName(attr_uri, attr_q_name, IGNORE_EXCEPTION);
    if (!parsed_name.has_value()) {
      continue;
    }

    if (check_duplicates) {
      QualifiedName dedup_key(g_null_atom, parsed_name->LocalName(),
                              parsed_name->NamespaceURI());
      if (!seen_attrs.insert(dedup_key).is_new_entry) {
        continue;
      }
    }

    AtomicString attr_value = g_empty_atom;
    if (xmlChar* raw_value =
            xmlNodeListGetString(result_doc, attr->children, /*inLine=*/1)) {
      attr_value = XMLCharToAtomicString(raw_value);
      xmlFree(raw_value);
    }

    if (*parsed_name == html_names::kIsAttr) {
      out_is = attr_value;
    }
    attributes.emplace_back(std::move(*parsed_name), std::move(attr_value));
  }
  return attributes;
}

class DirectDOMBuilder {
  STACK_ALLOCATED();

 public:
  DirectDOMBuilder(xmlDocPtr result_doc, Document& output_doc, size_t max_depth)
      : result_doc_(result_doc),
        output_doc_(output_doc),
        max_depth_(max_depth),
        scripting_enabled_(HTMLParserOptions(&output_doc).scripting_flag) {}

  DocumentFragment* Build() {
    CHECK(result_doc_);
    DocumentFragment* fragment = DocumentFragment::Create(output_doc_);
    dom_stack_.push_back(DirectDOMFrame{.parent = fragment});
    xml_next_stack_.push_back(result_doc_->children);

    while (!dom_stack_.empty()) {
      CHECK_EQ(dom_stack_.size(), xml_next_stack_.size());
      xmlNodePtr cur = xml_next_stack_.back();
      if (!cur) {
        PopFrame();
        continue;
      }
      xml_next_stack_.back() = cur->next;

      switch (cur->type) {
        case XML_TEXT_NODE:
        case XML_CDATA_SECTION_NODE:
          if (cur->content && cur->content[0]) {
            AppendText(XMLCharToString(cur->content));
          }
          break;
        case XML_COMMENT_NODE:
          HandleCommentNode(cur);
          break;
        case XML_ELEMENT_NODE:
          if (!HandleElementNode(cur)) {
            return UnwindAndFail();
          }
          break;
        default:
          // Drop PIs, DTDs, and other non-DOM nodes.
          break;
      }
    }
    return fragment;
  }

 private:
  void FlushPendingText() {
    if (pending_text_.empty()) {
      return;
    }
    ContainerNode* target = pending_text_parent_;
    pending_text_parent_ = nullptr;
    String text = pending_text_.ReleaseString();
    Node* last = target->lastChild();
    if (last && last->getNodeType() == Node::kTextNode) {
      To<Text>(last)->ParserAppendData(text);
    } else {
      target->ParserAppendChild(Text::Create(target->GetDocument(), text));
    }
  }

  void FinishActiveTbody() {
    if (Element* tbody = dom_stack_.back().active_tbody) {
      FlushPendingText();
      dom_stack_.back().active_tbody = nullptr;
      tbody->FinishParsingChildren();
    }
  }

  void PopFrame() {
    Element* tbody = dom_stack_.back().active_tbody;
    Element* to_finish = dom_stack_.back().element_to_finish;
    if (tbody || to_finish || dom_stack_.size() == 1) {
      FlushPendingText();
    }
    dom_stack_.pop_back();
    xml_next_stack_.pop_back();
    if (tbody) {
      tbody->FinishParsingChildren();
    }
    if (to_finish) {
      to_finish->FinishParsingChildren();
    }
  }

  DocumentFragment* UnwindAndFail() {
    pending_text_.Clear();
    pending_text_parent_ = nullptr;
    while (!dom_stack_.empty()) {
      Element* tbody = dom_stack_.back().active_tbody;
      Element* to_finish = dom_stack_.back().element_to_finish;
      dom_stack_.pop_back();
      xml_next_stack_.pop_back();
      if (tbody) {
        tbody->FinishParsingChildren();
      }
      if (to_finish) {
        to_finish->FinishParsingChildren();
      }
    }
    return nullptr;
  }

  void AppendText(const String& text) {
    ContainerNode* target_parent = dom_stack_.back().parent;
    if (Element* tbody = dom_stack_.back().active_tbody) {
      if (text.IsAllSpecialCharacters<IsHTMLSpace<UChar>>()) {
        target_parent = tbody;
      } else {
        FinishActiveTbody();
      }
    }
    if (pending_text_parent_ && pending_text_parent_ != target_parent) {
      FlushPendingText();
    }
    pending_text_parent_ = target_parent;
    pending_text_.Append(text);
  }

  void HandleCommentNode(xmlNodePtr cur) {
    FlushPendingText();
    ContainerNode* target_parent = dom_stack_.back().active_tbody;
    if (!target_parent) {
      target_parent = dom_stack_.back().parent;
    }
    target_parent->ParserAppendChild(Comment::Create(
        target_parent->GetDocument(), XMLCharToString(cur->content)));
  }

  ContainerNode* ResolveElementParent(const QualifiedName& q_name) {
    ContainerNode* target_parent = dom_stack_.back().parent;
    if (!IsA<HTMLTableElement>(target_parent)) {
      return target_parent;
    }
    if (!q_name.Matches(html_names::kTrTag)) {
      FinishActiveTbody();
      return target_parent;
    }
    Element* tbody = dom_stack_.back().active_tbody;
    if (!tbody) {
      Document& table_doc = target_parent->GetDocument();
      tbody = table_doc.CreateElement(
          html_names::kTbodyTag,
          CreateElementFlags::ByFragmentParser(&table_doc), g_null_atom,
          /*registry=*/nullptr);
      tbody->BeginParsingChildren();
      target_parent->ParserAppendChild(tbody);
      dom_stack_.back().active_tbody = tbody;
    }
    return tbody;
  }

  bool HandleElementNode(xmlNodePtr cur) {
    if (!cur->name || !cur->name[0] || dom_stack_.size() > max_depth_) {
      return false;
    }

    AtomicString ns_uri;
    AtomicString prefix = g_null_atom;
    if (!cur->ns || !cur->ns->href || !cur->ns->href[0]) {
      ns_uri = html_names::xhtmlNamespaceURI;
    } else {
      ns_uri = XMLCharToAtomicString(cur->ns->href);
      if (cur->ns->prefix && cur->ns->prefix[0]) {
        prefix = XMLCharToAtomicString(cur->ns->prefix);
      }
    }
    const AtomicString local_name =
        ns_uri == html_names::xhtmlNamespaceURI
            ? AtomicString(XMLCharToString(cur->name).ToAsciiLower())
            : XMLCharToAtomicString(cur->name);

    QualifiedName q_name(prefix, local_name, ns_uri);

    // Drop XHTML <frameset> subtrees and <frame> elements to approximate
    // in-body fragment parsing without hoisting live <frame src> loads.
    if (q_name.Matches(html_names::kFramesetTag) ||
        q_name.Matches(html_names::kFrameTag)) {
      return true;
    }

    // Skip XHTML <html>/<head>/<body> wrappers without creating elements or
    // running ParseAttribute() side effects (e.g., <body onload>), while
    // descending into their children.
    if (q_name.Matches(html_names::kHTMLTag) ||
        q_name.Matches(html_names::kHeadTag) ||
        q_name.Matches(html_names::kBodyTag)) {
      FinishActiveTbody();
      if (cur->children) {
        ContainerNode* parent = dom_stack_.back().parent;
        dom_stack_.push_back(DirectDOMFrame{.parent = parent});
        xml_next_stack_.push_back(cur->children);
      }
      return true;
    }

    FlushPendingText();
    ContainerNode* target_parent = ResolveElementParent(q_name);

    AtomicString is;
    Vector<Attribute, kAttributePrealloc> attributes =
        CollectAttributes(result_doc_, cur, ns_uri, is);

    Document& target_doc = target_parent->GetDocument();
    CreateElementFlags flags =
        CreateElementFlags::ByFragmentParser(&target_doc);
    if (q_name.Matches(html_names::kScriptTag)) {
      // Match HTML fragment parsing with
      // kAllowScriptingContentAndDoNotMarkAlreadyStarted so HTML <script>
      // executes on insertion (while SVG <script> stays parser-inserted
      // and inert).
      flags.SetCreatedByParser(false, nullptr);
    }

    // Pass a null registry to match legacy HTML fragment parsing in
    // CreateFragmentForTransformToFragment().
    Element* new_element =
        target_doc.CreateElement(q_name, flags, is, /*registry=*/nullptr);
    new_element->ParserSetAttributes(attributes);
    new_element->BeginParsingChildren();

    if (IsInertTextContainerTag(q_name, scripting_enabled_)) {
      // Populate the inert Text child and finish parsing before appending so
      // that even if re-entrant JS connected `target_parent`, <script> already
      // has its complete text before connecting.
      if (cur->children) {
        String text = SerializeChildrenAsHTMLText(result_doc_, cur);
        if (!text.empty()) {
          new_element->ParserAppendChild(Text::Create(target_doc, text));
        }
      }
      new_element->FinishParsingChildren();
      target_parent->ParserAppendChild(new_element);
      return true;
    }

    target_parent->ParserAppendChild(new_element);

    ContainerNode* child_parent = new_element;
    if (auto* template_element = DynamicTo<HTMLTemplateElement>(new_element)) {
      child_parent = template_element->content();
    }

    if (child_parent && cur->children) {
      dom_stack_.push_back(DirectDOMFrame{.parent = child_parent,
                                          .element_to_finish = new_element});
      xml_next_stack_.push_back(cur->children);
    } else {
      new_element->FinishParsingChildren();
    }
    return true;
  }

  xmlDocPtr result_doc_;
  Document& output_doc_;
  size_t max_depth_;
  bool scripting_enabled_;
  // Keep Oilpan Members in a HeapVector and raw libxml2 pointers in a parallel
  // stack-local Vector so no raw libxml2 pointer lives inside a GC container.
  HeapVector<DirectDOMFrame> dom_stack_;
  Vector<xmlNodePtr> xml_next_stack_;
  // Buffer consecutive text (including across dropped PIs/wrappers) so merging
  // stays O(N) instead of calling ParserAppendData repeatedly.
  StringBuilder pending_text_;
  ContainerNode* pending_text_parent_ = nullptr;
};

}  // namespace

// static
DocumentFragment* XSLTProcessor::BuildFragmentFromXMLDoc(xmlDocPtr result_doc,
                                                         Document& output_doc,
                                                         size_t max_depth) {
  return DirectDOMBuilder(result_doc, output_doc, max_depth).Build();
}

std::optional<XSLTProcessor::TransformResult> XSLTProcessor::ApplyStylesheet(
    Node* source_node,
    bool force_html_output) {
  Document* owner_document = &source_node->GetDocument();

  SetXSLTLoadCallBack(DocLoaderFunc, this, owner_document->Fetcher());
  absl::Cleanup cleanup = [this] {
    SetXSLTLoadCallBack(nullptr, nullptr, nullptr);
    stylesheet_ = nullptr;
  };

  xsltStylesheetPtr raw_sheet =
      XsltStylesheetPointer(document_, stylesheet_, stylesheet_root_node_);
  if (!raw_sheet) {
    return std::nullopt;
  }
  stylesheet_->ClearDocuments();

  const xmlChar* declared_method = nullptr;
  XSLT_GET_IMPORT_PTR(declared_method, raw_sheet, method);
  const bool has_declared_method = declared_method != nullptr;

  if (!raw_sheet->method && force_html_output) {
    raw_sheet->method = xmlCharStrdup("html");
  }
  std::unique_ptr<xsltStylesheet, TransformResult::StylesheetDeleter> sheet(
      raw_sheet);

  bool should_free_source_doc = false;
  xmlDocPtr source_doc = XmlDocPtrFromNode(source_node, should_free_source_doc);
  if (!source_doc) {
    return std::nullopt;
  }

  // If XSLT is globally enabled, the XML parser (xml_document_parser.cc)
  // stops parsing as soon as it sees an XSL stylesheet processing
  // instruction, and hands the document over to libxslt. This means the XML
  // parser never reaches the <alert> tag, so it never has a chance to set
  // IsCAPAlert() to true or increment the kXmlCAPAlert UseCounter. We catch
  // that case here when libxslt parses the document.
  xmlNodePtr root_element = xmlDocGetRootElement(source_doc);
  if (root_element && root_element->name &&
      xmlStrEqual(root_element->name, (const xmlChar*)"alert")) {
    const char* ns_href =
        (root_element->ns && root_element->ns->href)
            ? reinterpret_cast<const char*>(root_element->ns->href)
            : "";
    if (IsCAPAlertNamespace(ns_href)) {
      owner_document->SetIsCAPAlert(true);
      UseCounter::Count(owner_document, WebFeature::kXmlCAPAlert);
      UseCounter::Count(owner_document, WebFeature::kXmlCAPAlertWithXSLT);
    }
  }

  // The XML declaration would prevent parsing the result as a fragment,
  // and it's not needed even for documents, as the result of this
  // function is always immediately parsed.
  raw_sheet->omitXmlDeclaration = true;

  // Double the number of vars xslt uses internally before it is used in
  // xsltNewTransformContext. See http://crbug.com/796505
  DCHECK(xsltMaxVars == kDoubleXsltMaxVars ||
         xsltMaxVars == kDoubleXsltMaxVars / 2)
      << "We should be doubling xsltMaxVars' default value from libxslt with "
         "our new value. actual value: "
      << xsltMaxVars;
  xsltMaxVars = kDoubleXsltMaxVars;

  xsltTransformContextPtr transform_context =
      xsltNewTransformContext(raw_sheet, source_doc);
  if (!transform_context) {
    if (should_free_source_doc) {
      xmlFreeDoc(source_doc);
    }
    return std::nullopt;
  }
  RegisterXSLTExtensions(transform_context, source_node->GetExecutionContext());

  xsltSecurityPrefsPtr security_prefs = xsltNewSecurityPrefs();
  // Read permissions are checked by docLoaderFunc.
  CHECK_EQ(0, xsltSetSecurityPrefs(security_prefs, XSLT_SECPREF_WRITE_FILE,
                                   xsltSecurityForbid));
  CHECK_EQ(0,
           xsltSetSecurityPrefs(security_prefs, XSLT_SECPREF_CREATE_DIRECTORY,
                                xsltSecurityForbid));
  CHECK_EQ(0, xsltSetSecurityPrefs(security_prefs, XSLT_SECPREF_WRITE_NETWORK,
                                   xsltSecurityForbid));
  CHECK_EQ(0, xsltSetCtxtSecurityPrefs(security_prefs, transform_context));

  // <http://bugs.webkit.org/show_bug.cgi?id=16077>: XSLT processor
  // <xsl:sort> algorithm only compares by code point.
  xsltSetCtxtSortFunc(transform_context, XsltUnicodeSortFunction);

  // This is a workaround for a bug in libxslt.
  // The bug has been fixed in version 1.1.13, so once we ship that this
  // can be removed.
  if (!transform_context->globalVars) {
    transform_context->globalVars = xmlHashCreate(20);
  }

  Vector<char*> params = XsltParamArrayFromParameterMap(parameters_);
  xsltQuoteUserParams(
      transform_context,
      static_cast<const char**>(static_cast<void*>(params.data())));
  xmlDocPtr result_doc = xsltApplyStylesheetUser(
      raw_sheet, source_doc, nullptr, nullptr, nullptr, transform_context);

  xsltFreeTransformContext(transform_context);
  xsltFreeSecurityPrefs(security_prefs);
  FreeXsltParamArray(params);

  if (should_free_source_doc) {
    xmlFreeDoc(source_doc);
  }

  if (!result_doc) {
    return std::nullopt;
  }
  return TransformResult{
      .sheet = std::move(sheet),
      .result_doc =
          std::unique_ptr<xmlDoc, TransformResult::DocDeleter>(result_doc),
      .has_declared_method = has_declared_method,
  };
}

bool XSLTProcessor::TransformToString(Node* source_node,
                                      String& mime_type,
                                      String& result_string,
                                      String& result_encoding) {
  std::optional<TransformResult> transform =
      ApplyStylesheet(source_node, mime_type == "text/html");
  if (!transform.has_value()) {
    return false;
  }

  bool success = SaveResultToString(transform->result_doc.get(),
                                    transform->sheet.get(), result_string);
  if (success) {
    mime_type =
        ResultMIMEType(transform->result_doc.get(), transform->sheet.get());
    result_encoding =
        reinterpret_cast<const char*>(transform->result_doc->encoding);
  }
  return success;
}

DocumentFragment* XSLTProcessor::TransformToFragmentDirectDOM(
    Node* source_node,
    Document& output_doc) {
  CHECK(RuntimeEnabledFeatures::XSLTTransformToFragmentDirectDOMEnabled());
  static constexpr size_t kMaxDirectDOMTreeDepth = 5000;

  std::optional<TransformResult> transform =
      ApplyStylesheet(source_node, /*force_html_output=*/false);
  if (!transform.has_value()) {
    return nullptr;
  }

  if (!transform->has_declared_method &&
      (IsA<HTMLDocument>(output_doc) ||
       transform->result_doc->type == XML_HTML_DOCUMENT_NODE)) {
    // Free the stylesheet before walking result_doc (res->dict retains its own
    // reference to the stylesheet dict).
    transform->sheet.reset();
    return BuildFragmentFromXMLDoc(transform->result_doc.get(), output_doc,
                                   kMaxDirectDOMTreeDepth);
  }

  String result_string;
  if (!SaveResultToString(transform->result_doc.get(), transform->sheet.get(),
                          result_string)) {
    return nullptr;
  }
  String result_mime_type =
      ResultMIMEType(transform->result_doc.get(), transform->sheet.get());
  transform.reset();
  return CreateFragmentForTransformToFragment(result_string, result_mime_type,
                                              output_doc);
}

}  // namespace blink
