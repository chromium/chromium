/*
 * Copyright (C) 2000 Peter Kelly (pmk@post.com)
 * Copyright (C) 2006, 2008, 2009 Apple Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/dom/processing_instruction.h"

#include <memory>

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/css/counters_attachment_context.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/media_list.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_sheet_contents.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/increment_load_event_delay_count.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/editing/serializers/markup_formatter.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/loader/resource/css_style_sheet_resource.h"
#include "third_party/blink/renderer/core/loader/resource/xsl_style_sheet_resource.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image_chrome_client.h"
#include "third_party/blink/renderer/core/xml/document_xslt.h"
#include "third_party/blink/renderer/core/xml/parser/xml_document_parser.h"  // for parseAttributes()
#include "third_party/blink/renderer/core/xml/parser/xml_document_parser_rs.h"
#include "third_party/blink/renderer/core/xml/xsl_style_sheet.h"
#include "third_party/blink/renderer/core/xml/xslt_processor.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

namespace {

bool IsLocalSheet(const String& href) {
  return href.length() > 1 && href[0] == '#';
}

}  // namespace

ProcessingInstruction::ProcessingInstruction(Document& document,
                                             const String& target,
                                             const String& data)
    : CharacterData(document, data, kCreateProcessingInstruction),
      target_(target),
      loading_(false),
      alternate_(false),
      is_css_(false),
      is_xsl_(false),
      listener_for_xslt_(nullptr) {}

ProcessingInstruction::~ProcessingInstruction() = default;

bool ProcessingInstruction::IsXSL() const {
  CHECK(!is_xsl_ ||
        XSLTProcessor::IsXSLTEnabled(GetDocument().GetExecutionContext()));
  return is_xsl_;
}

void ProcessingInstruction::DisallowXSL() {
  if (!is_xsl_) {
    return;
  }
  DocumentXSLT::ProcessingInstructionRemovedFromDocument(GetDocument(), this);
  is_xsl_ = false;
  if (sheet_) {
    ClearSheet();
  }
  ClearResource();
  loading_ = false;
}

EventListener* ProcessingInstruction::EventListenerForXSLT() {
  if (!listener_for_xslt_) {
    return nullptr;
  }

  return listener_for_xslt_->ToEventListener();
}

void ProcessingInstruction::ClearEventListenerForXSLT() {
  if (listener_for_xslt_) {
    listener_for_xslt_->Detach();
    listener_for_xslt_.Clear();
  }
}

String ProcessingInstruction::nodeName() const {
  return target_;
}

CharacterData* ProcessingInstruction::CloneWithData(Document& factory,
                                                    const String& data) const {
  // FIXME: Is it a problem that this does not copy local_href_?
  // What about other data members?
  return MakeGarbageCollected<ProcessingInstruction>(factory, target_, data);
}

void ProcessingInstruction::DidChangeData() {
  attributes_dirty_ = true;
  MaybeRegisterPatchMarker();
  bool was_xsl = is_xsl_;
  String href;
  String charset;
  CheckStyleSheet(href, charset);
  if (isConnected()) {
    if (was_xsl && !is_xsl_) {
      DocumentXSLT::ProcessingInstructionRemovedFromDocument(GetDocument(),
                                                             this);
      GetDocument().GetStyleEngine().AddStyleSheetCandidateNode(*this);
    } else if (!was_xsl && is_xsl_) {
      is_xsl_ = false;
      GetDocument().GetStyleEngine().RemoveStyleSheetCandidateNode(
          *this, *parentNode());
      is_xsl_ = true;
      DocumentXSLT::ProcessingInstructionInsertedIntoDocument(GetDocument(),
                                                              this);
    }
  }
  UpdateStylesheetIfNeeded();
}

void ProcessingInstruction::UpdateStylesheetIfNeeded() {
  if (!IsXMLStylesheet()) {
    return;
  }

  if (sheet_) {
    if (sheet_->IsLoading()) {
      RemovePendingSheet();
    }
    ClearSheet();
  }

  String href;
  String charset;
  if (CheckStyleSheet(href, charset)) {
    ProcessStylesheet(href, charset);
  }
}

void ProcessingInstruction::ProcessAttributesIfNeeded() {
  if (!attributes_dirty_) {
    return;
  }

  attributes_dirty_ = false;
  attributes_.clear();
  // see http://www.w3.org/TR/xml-stylesheet/
  // ### support stylesheet included in a fragment of this (or another)
  // document
  // ### make sure this gets called when adding from javascript
  bool attrs_ok;
  HashMap<String, String> attrs;
  if (RuntimeEnabledFeatures::XMLParsingRustEnabled()) {
    attrs = blink::ParseAttributesRust(data_, attrs_ok);
  } else {
    attrs = blink::ParseAttributes(data_, attrs_ok);
  }
  if (!attrs_ok) {
    return;
  }

  for (const auto& pair : attrs) {
    attributes_.push_back(
        KeyValuePair<AtomicString, AtomicString>(pair.key, pair.value));
  }
}

bool ProcessingInstruction::ValidateAttributeName(
    const AtomicString& name,
    ExceptionState& exception_state) const {
  const bool valid_name =
      RuntimeEnabledFeatures::ProcessingInstructionXmlValidationEnabled()
          ? MatchesXMLName(name)
          : Document::IsValidAttributeLocalName(name);
  if (!valid_name) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidCharacterError,
        StrCat({"Invalid attribute name: ", name}));
    return false;
  }
  return true;
}

bool ProcessingInstruction::ValidateAttributeValue(
    const AtomicString& value,
    ExceptionState& exception_state) const {
  if (RuntimeEnabledFeatures::ProcessingInstructionXmlValidationEnabled() &&
      !MatchesXMLChars(value)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidCharacterError,
        StrCat({"Invalid attribute value: ", value}));
    return false;
  }
  return true;
}

const AtomicString& ProcessingInstruction::GetAttributeValue(
    const AtomicString& name,
    const AtomicString& default_value) {
  ProcessAttributesIfNeeded();
  for (const auto& pair : attributes_) {
    if (pair.key == name) {
      return pair.value;
    }
  }
  return default_value;
}

bool ProcessingInstruction::hasAttribute(const AtomicString& name) {
  ProcessAttributesIfNeeded();
  for (const auto& pair : attributes_) {
    if (pair.key == name) {
      return true;
    }
  }
  return false;
}

void ProcessingInstruction::SetAttribute(const AtomicString& name,
                                         const AtomicString& value) {
  DCHECK(ValidateAttributeName(name, ASSERT_NO_EXCEPTION));
  DCHECK(ValidateAttributeValue(value, ASSERT_NO_EXCEPTION));

  ProcessAttributesIfNeeded();
  for (auto& pair : attributes_) {
    if (pair.key == name) {
      pair.value = value;
      UpdateDataFromAttributes();
      return;
    }
  }
  attributes_.push_back(KeyValuePair<AtomicString, AtomicString>(name, value));
  UpdateDataFromAttributes();
}

void ProcessingInstruction::removeAttribute(const AtomicString& name) {
  ProcessAttributesIfNeeded();
  const wtf_size_t size = attributes_.size();
  for (wtf_size_t i = 0; i < size; ++i) {
    if (attributes_[i].key == name) {
      attributes_.EraseAt(i);
      UpdateDataFromAttributes();
      return;
    }
  }
}

bool ProcessingInstruction::ToggleAttribute(const AtomicString& name,
                                            std::optional<bool> force,
                                            ExceptionState& exception_state) {
  if (!ValidateAttributeName(name, exception_state)) {
    return false;
  }

  const bool already_there = hasAttribute(name);
  force = force.value_or(!already_there);

  if (*force) {
    if (!already_there) {
      SetAttribute(name, g_empty_atom);
    }
    return true;
  } else {
    removeAttribute(name);
    return false;
  }
}

bool ProcessingInstruction::hasAttributes() {
  ProcessAttributesIfNeeded();
  return !attributes_.empty();
}

Vector<AtomicString> ProcessingInstruction::getAttributeNames() {
  ProcessAttributesIfNeeded();
  Vector<AtomicString> names;
  names.reserve(attributes_.size());
  for (const auto& pair : attributes_) {
    names.push_back(pair.key);
  }
  return names;
}

void ProcessingInstruction::UpdateDataFromAttributes() {
  StringBuilder builder;
  const wtf_size_t size = attributes_.size();
  for (wtf_size_t i = 0; i < size; ++i) {
    if (i) {
      builder.Append(" ");
    }
    builder.Append(attributes_[i].key);
    builder.Append("=\"");
    MarkupFormatter::AppendCharactersReplacingEntities(
        attributes_[i].value, kEntityMaskInPiAttributeValue, builder);
    builder.Append("\"");
  }
  SetDataFromAttributeChange(builder.ReleaseString());
  MaybeRegisterPatchMarker();
  UpdateStylesheetIfNeeded();
}

const AtomicString& ProcessingInstruction::PatchMarkerName() {
  if (target_ != "start" && target_ != "marker") {
    return g_empty_atom;
  }
  static base::NoDestructor<AtomicString> kNamePseudoAttr(
      AtomicString::FromLiteral<"name">());
  return GetAttributeValue(*kNamePseudoAttr, g_empty_atom);
}

void ProcessingInstruction::MaybeRegisterPatchMarker() {
  if (RuntimeEnabledFeatures::HTMLPatchingMarkerMapEnabled() &&
      IsInTreeScope() && !PatchMarkerName().empty()) {
    GetTreeScope().AddPatchMarker(*this);
  }
}

bool ProcessingInstruction::IsXMLStylesheet() const {
  return (target_ == "xml-stylesheet") && GetDocument().GetFrame() &&
         (parentNode() == GetDocument());
}

bool ProcessingInstruction::CheckStyleSheet(String& href, String& charset) {
  if (!IsXMLStylesheet()) {
    return false;
  }

  ProcessAttributesIfNeeded();

  static base::NoDestructor<AtomicString> kType(
      AtomicString::FromLiteral<"type">());
  static base::NoDestructor<AtomicString> kHref(
      AtomicString::FromLiteral<"href">());
  static base::NoDestructor<AtomicString> kCharset(
      AtomicString::FromLiteral<"charset">());
  static base::NoDestructor<AtomicString> kAlternate(
      AtomicString::FromLiteral<"alternate">());
  static base::NoDestructor<AtomicString> kTitle(
      AtomicString::FromLiteral<"title">());
  static base::NoDestructor<AtomicString> kMedia(
      AtomicString::FromLiteral<"media">());

  AtomicString type = GetAttributeValue(*kType, g_empty_atom);

  is_css_ = type.empty() || type == "text/css";
  is_xsl_ = (type == "text/xml" || type == "text/xsl" ||
             type == "application/xml" || type == "application/xhtml+xml" ||
             type == "application/rss+xml" || type == "application/atom+xml");
  if (!is_css_ && !is_xsl_) {
    return false;
  }

  if (is_xsl_ &&
      !XSLTProcessor::IsXSLTEnabled(GetDocument().GetExecutionContext())) {
    XSLTProcessor::ReportXSLTDisabled(GetDocument(),
                                      /*exception_state*/ nullptr);
    is_xsl_ = false;
    return false;
  }

  href = GetAttributeValue(*kHref, g_empty_atom);

  // Disallow "external" XSLT stylesheets in SVG documents in image contexts.
  if (is_xsl_ && SVGImage::IsInSVGImage(this) && !IsLocalSheet(href)) {
    is_xsl_ = false;
    return false;
  }

  if (is_xsl_ && GetDocument().IsSVGDocument()) {
    if (SVGImage::IsInSVGImage(this)) {
      // Encountering XSL inside an external SVG image can't be counted through
      // the document we retrieve through GetDocument() here, as that is the SVG
      // document of the image. Instead, we set the flag on the SVG image, and
      // in SVGImage::UpdateUseCountersAfterLoad() send the use counter as part
      // of the metrics of the embedding document, not the SVG document of the
      // image.
      if (Page* page = GetDocument().GetPage()) {
        if (auto* client =
                DynamicTo<IsolatedSVGChromeClient>(&page->GetChromeClient())) {
          client->SetDidEncounterXSL();
        }
      }
    } else {
      UseCounter::Count(GetDocument(), WebFeature::kXSLPIInSVGStandaloneDoc);
    }
  }

  charset = GetAttributeValue(*kCharset, g_empty_atom);
  alternate_ = GetAttributeValue(*kAlternate, g_empty_atom) == "yes";
  title_ = GetAttributeValue(*kTitle, g_empty_atom);
  media_ = GetAttributeValue(*kMedia, g_empty_atom);

  return !alternate_ || !title_.empty();
}

void ProcessingInstruction::ProcessStylesheet(const String& href,
                                              const String& charset) {
  CHECK(IsXMLStylesheet());
  if (IsLocalSheet(href)) {
    local_href_ = href.substr(1);
    // We need to make a synthetic XSLStyleSheet that is embedded.
    // It needs to be able to kick off import/include loads that
    // can hang off some parent sheet.
    if (is_xsl_) {
      KURL final_url(local_href_);
      sheet_ = MakeGarbageCollected<XSLStyleSheet>(this, final_url.GetString(),
                                                   final_url, true);
      loading_ = false;
    }

    // crbug.com/496271580: Clear the resource to prevent late-arriving
    // network responses from being processed if the stylesheet has
    // switched to a local source.
    ClearResource();
    return;
  }

  ClearResource();

  ResourceLoaderOptions options(GetExecutionContext()->GetCurrentWorld());
  options.initiator_info.name =
      fetch_initiator_type_names::kProcessinginstruction;
  FetchParameters params(ResourceRequest(GetDocument().CompleteURL(href)),
                         options);
  loading_ = true;
  if (is_xsl_) {
    params.MutableResourceRequest().SetMode(
        network::mojom::RequestMode::kSameOrigin);
    XSLStyleSheetResource::Fetch(params, GetDocument().Fetcher(), this);
  } else {
    params.SetCharset(charset.empty() ? GetDocument().Encoding()
                                      : TextEncoding(charset));
    GetDocument().GetStyleEngine().AddPendingBlockingSheet(
        *this, PendingSheetType::kBlocking);
    CSSStyleSheetResource::Fetch(params, GetDocument().Fetcher(), this);
  }
}

bool ProcessingInstruction::IsLoading() const {
  if (loading_) {
    return true;
  }
  if (!sheet_) {
    return false;
  }
  return sheet_->IsLoading();
}

bool ProcessingInstruction::SheetLoaded() {
  if (!IsLoading()) {
    if (!DocumentXSLT::SheetLoaded(GetDocument(), this)) {
      RemovePendingSheet();
    }
    return true;
  }
  return false;
}

void ProcessingInstruction::NotifyFinished(Resource* resource) {
  if (!isConnected()) {
    DCHECK(!sheet_);
    return;
  }

  std::unique_ptr<IncrementLoadEventDelayCount> delay =
      is_xsl_ ? std::make_unique<IncrementLoadEventDelayCount>(GetDocument())
              : nullptr;
  if (is_xsl_) {
    sheet_ = MakeGarbageCollected<XSLStyleSheet>(
        this, resource->Url(), resource->GetResponse().ResponseUrl(), false);
    To<XSLStyleSheet>(sheet_.Get())
        ->ParseString(To<XSLStyleSheetResource>(resource)->Sheet());
  } else {
    DCHECK(is_css_);
    auto* style_resource = To<CSSStyleSheetResource>(resource);
    auto* parser_context = MakeGarbageCollected<CSSParserContext>(
        GetDocument(), style_resource->GetResponse().ResponseUrl(),
        style_resource->GetResponse().IsCorsSameOrigin(),
        style_resource->GetReferrer(), style_resource->Encoding());
    if (style_resource->GetResourceRequest().IsAdResource()) {
      parser_context->SetIsAdRelated();
    }

    auto* new_sheet = MakeGarbageCollected<StyleSheetContents>(
        parser_context, style_resource->Url());

    auto* css_sheet = MakeGarbageCollected<CSSStyleSheet>(new_sheet, *this);
    css_sheet->setDisabled(alternate_);
    css_sheet->SetTitle(title_);
    if (!alternate_ && !title_.empty()) {
      GetDocument().GetStyleEngine().SetPreferredStylesheetSetNameIfNotSet(
          title_);
    }
    css_sheet->SetMediaQueries(
        MediaQuerySet::Create(media_, GetExecutionContext()));
    sheet_ = css_sheet;
    // We don't need the cross-origin security check here because we are
    // getting the sheet text in "strict" mode. This enforces a valid CSS MIME
    // type.
    css_sheet->Contents()->ParseString(
        style_resource->SheetText(parser_context));
  }

  ClearResource();
  loading_ = false;

  if (is_css_) {
    To<CSSStyleSheet>(sheet_.Get())->Contents()->CheckLoaded();
  } else if (is_xsl_) {
    To<XSLStyleSheet>(sheet_.Get())->CheckLoaded();
  }
}

Node::InsertionNotificationRequest ProcessingInstruction::InsertedInto(
    ContainerNode& insertion_point) {
  CharacterData::InsertedInto(insertion_point);
  MaybeRegisterPatchMarker();
  if (!insertion_point.isConnected()) {
    return kInsertionDone;
  }
  return Node::kInsertionShouldCallDidNotifySubtreeInsertions;
}

void ProcessingInstruction::DidNotifySubtreeInsertionsToDocument() {
  CharacterData::DidNotifySubtreeInsertionsToDocument();

  String href;
  String charset;
  bool is_valid = CheckStyleSheet(href, charset);
  if (!DocumentXSLT::ProcessingInstructionInsertedIntoDocument(GetDocument(),
                                                               this)) {
    GetDocument().GetStyleEngine().AddStyleSheetCandidateNode(*this);
  }
  if (is_valid) {
    ProcessStylesheet(href, charset);
  }
}

void ProcessingInstruction::RemovedFrom(ContainerNode& insertion_point) {
  CharacterData::RemovedFrom(insertion_point);
  if (!insertion_point.isConnected()) {
    return;
  }

  // No need to remove XSLStyleSheet from StyleEngine.
  if (!DocumentXSLT::ProcessingInstructionRemovedFromDocument(GetDocument(),
                                                              this)) {
    GetDocument().GetStyleEngine().RemoveStyleSheetCandidateNode(
        *this, insertion_point);
  }

  if (IsLoading()) {
    RemovePendingSheet();
  }

  if (sheet_) {
    DCHECK_EQ(sheet_->ownerNode(), this);
    ClearSheet();
  }

  // No need to remove pending sheets.
  ClearResource();
}

void ProcessingInstruction::ClearSheet() {
  DCHECK(sheet_);
  sheet_.Release()->ClearOwnerNode();
}

void ProcessingInstruction::RemovePendingSheet() {
  if (is_xsl_) {
    return;
  }
  GetDocument().GetStyleEngine().RemovePendingBlockingSheet(
      *this, PendingSheetType::kBlocking);
}

void ProcessingInstruction::Trace(Visitor* visitor) const {
  visitor->Trace(sheet_);
  visitor->Trace(listener_for_xslt_);
  CharacterData::Trace(visitor);
  ResourceClient::Trace(visitor);
}

}  // namespace blink
