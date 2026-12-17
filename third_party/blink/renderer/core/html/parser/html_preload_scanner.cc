/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
 * Copyright (C) 2009 Torch Mobile, Inc. http://www.torchmobile.com/
 * Copyright (C) 2010 Google Inc. All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/parser/html_preload_scanner.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <variant>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "services/network/public/mojom/content_security_policy.mojom-blink.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/script/script_type.mojom-blink.h"
#include "third_party/blink/renderer/core/css/css_primitive_value.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/media_list.h"
#include "third_party/blink/renderer/core/css/media_query_evaluator.h"
#include "third_party/blink/renderer/core/css/media_values_cached.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/parser/sizes_attribute_parser.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/viewport_data.h"
#include "third_party/blink/renderer/core/html/blocking_attribute.h"
#include "third_party/blink/renderer/core/html/client_hints_util.h"
#include "third_party/blink/renderer/core/html/cross_origin_attribute.h"
#include "third_party/blink/renderer/core/html/html_dimension.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_meta_element.h"
#include "third_party/blink/renderer/core/html/link_rel_attribute.h"
#include "third_party/blink/renderer/core/html/loading_attribute.h"
#include "third_party/blink/renderer/core/html/parser/background_html_scanner.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/parser/html_srcset_parser.h"
#include "third_party/blink/renderer/core/html/parser/html_tokenizer.h"
#include "third_party/blink/renderer/core/html/parser/html_tree_builder.h"
#include "third_party/blink/renderer/core/html_element_lookup_trie.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/lcp_critical_path_predictor/lcp_critical_path_predictor.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/fetch_priority_attribute.h"
#include "third_party/blink/renderer/core/loader/preload_helper.h"
#include "third_party/blink/renderer/core/loader/web_bundle/script_web_bundle_rule.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/script/script_loader.h"
#include "third_party/blink/renderer/core/script_type_names.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/loader/fetch/client_hints_preferences.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/integrity_metadata.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/subresource_integrity.h"
#include "third_party/blink/renderer/platform/network/mime/content_type.h"
#include "third_party/blink/renderer/platform/network/mime/mime_type_registry.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/ascii_ctype.h"
#include "third_party/blink/renderer/platform/wtf/text/string_impl.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace blink {

namespace {

bool Match(const AtomicString& name, const QualifiedName& q_name) {
  return q_name.LocalName() == name;
}

// https://html.spec.whatwg.org/multipage/syntax.html#void-elements
bool IsVoidElement(const StringImpl* tag_impl) {
  return Match(tag_impl, html_names::kAreaTag) ||
         Match(tag_impl, html_names::kBaseTag) ||
         Match(tag_impl, html_names::kBrTag) ||
         Match(tag_impl, html_names::kColTag) ||
         Match(tag_impl, html_names::kEmbedTag) ||
         Match(tag_impl, html_names::kHrTag) ||
         Match(tag_impl, html_names::kImgTag) ||
         Match(tag_impl, html_names::kInputTag) ||
         Match(tag_impl, html_names::kLinkTag) ||
         Match(tag_impl, html_names::kMetaTag) ||
         Match(tag_impl, html_names::kSourceTag) ||
         Match(tag_impl, html_names::kTrackTag) ||
         Match(tag_impl, html_names::kWbrTag);
}

String InitiatorFor(const StringImpl* tag_impl, bool link_is_modulepreload) {
  DCHECK(tag_impl);
  if (Match(tag_impl, html_names::kImgTag))
    return html_names::kImgTag.LocalName();
  if (Match(tag_impl, html_names::kInputTag))
    return html_names::kInputTag.LocalName();
  if (Match(tag_impl, html_names::kLinkTag)) {
    if (link_is_modulepreload)
      return fetch_initiator_type_names::kOther;
    return html_names::kLinkTag.LocalName();
  }
  if (Match(tag_impl, html_names::kScriptTag))
    return html_names::kScriptTag.LocalName();
  if (Match(tag_impl, html_names::kVideoTag))
    return html_names::kVideoTag.LocalName();
  NOTREACHED();
}

bool MediaAttributeMatches(const MediaValuesCached& media_values,
                           const String& attribute_value) {
  // Since this is for preload scanning only, ExecutionContext-based origin
  // trials for media queries are not needed.
  MediaQuerySet* media_queries =
      MediaQuerySet::Create(attribute_value, nullptr);
  MediaQueryEvaluator* media_query_evaluator =
      MakeGarbageCollected<MediaQueryEvaluator>(&media_values);
  return media_query_evaluator->Eval(*media_queries);
}

void ScanScriptWebBundle(
    const String& inline_text,
    const KURL& base_url,
    scoped_refptr<const PreloadRequest::ExclusionInfo>& exclusion_info) {
  auto rule_or_error =
      ScriptWebBundleRule::ParseJson(inline_text, base_url, /*logger*/ nullptr);
  if (!std::holds_alternative<ScriptWebBundleRule>(rule_or_error)) {
    return;
  }
  auto& rule = std::get<ScriptWebBundleRule>(rule_or_error);

  HashSet<KURL> scopes;
  HashSet<KURL> resources;
  if (exclusion_info) {
    scopes = exclusion_info->scopes();
    resources = exclusion_info->resources();
  }

  for (const KURL& scope_url : rule.scope_urls())
    scopes.insert(scope_url);
  for (const KURL& resource_url : rule.resource_urls())
    resources.insert(resource_url);

  exclusion_info = base::MakeRefCounted<PreloadRequest::ExclusionInfo>(
      base_url, std::move(scopes), std::move(resources));
}

void ScanScriptWebBundle(
    const HTMLToken::DataVector& data,
    const KURL& base_url,
    scoped_refptr<const PreloadRequest::ExclusionInfo>& exclusion_info) {
  ScanScriptWebBundle(data.AsString(), base_url, exclusion_info);
}

// LINT.IfChange(PreloadRelevantOrRawTextTags)
// Length of "plaintext", the longest tag name in `kPreloadOrRawTextTagTable`.
constexpr wtf_size_t kMaxPreloadRelevantTagLen = 9;

ALWAYS_INLINE bool IsPreloadRelevantOrRawTextTag(
    base::span<const LChar> lower) {
  // Lookup table for tags that `TokenPreloadScanner::Scan` inspects or that
  // `HTMLTokenizer::SpeculativeStateForTag` switches out of `kDataState`.
  static constexpr auto kPreloadOrRawTextTagTable = [] {
    using html_names::HTMLTag;
    // Size by `kTagsCount + 1` because `HTMLTag` values run from `0`
    // (`kUnknown`) through `kTagsCount`.
    std::array<bool, html_names::kTagsCount + 1> table = {};
    for (const HTMLTag tag : {
             HTMLTag::kBase,      HTMLTag::kBody,     HTMLTag::kIFrame,
             HTMLTag::kImage,     HTMLTag::kImg,      HTMLTag::kInput,
             HTMLTag::kLink,      HTMLTag::kMeta,     HTMLTag::kNoembed,
             HTMLTag::kNoframes,  HTMLTag::kNoscript, HTMLTag::kPicture,
             HTMLTag::kPlaintext, HTMLTag::kScript,   HTMLTag::kSource,
             HTMLTag::kStyle,     HTMLTag::kTemplate, HTMLTag::kTextarea,
             HTMLTag::kTitle,     HTMLTag::kVideo,    HTMLTag::kXmp,
         }) {
      table[static_cast<size_t>(tag)] = true;
    }
    return table;
  }();

  const html_names::HTMLTag tag = LookupHtmlTag(lower);
  if (tag != html_names::HTMLTag::kUnknown) {
    return kPreloadOrRawTextTagTable[static_cast<size_t>(tag)];
  }
  const auto name = base::as_string_view(lower);
  return name == "svg" || name == "math";
}
// LINT.ThenChange(
//   //third_party/blink/renderer/core/html/parser/html_tokenizer.cc:SpeculativeStateForTag,
//   //third_party/blink/renderer/core/html/parser/html_preload_scanner.cc:TokenPreloadScannerScan,
//   //third_party/blink/renderer/core/html/parser/html_preload_scanner.cc:StartTagScannerTags
// )

enum class TagKind { kStart, kEnd };

struct ParsedLowerAsciiTagName {
  wtf_size_t end_pos;
  wtf_size_t length;
  std::array<LChar, kMaxPreloadRelevantTagLen> lower;
};

template <class Char>
ALWAYS_INLINE wtf_size_t TrimTrailingCR(base::span<const Char> span,
                                        wtf_size_t committed) {
  // Leave a trailing '\r' so `InputStreamPreprocessor` preserves
  // chunk-spanning "\r\n" collapsing via `skip_next_new_line_`.
  return committed > 0 && span[committed - 1] == '\r' ? committed - 1
                                                      : committed;
}

template <class Char>
std::optional<ParsedLowerAsciiTagName> ReadLowerAsciiTagName(
    base::span<const Char> span,
    wtf_size_t start,
    TagKind tag_kind) {
  const wtf_size_t span_size = base::checked_cast<wtf_size_t>(span.size());
  if (start >= span_size || !IsAsciiAlpha(span[start])) {
    return std::nullopt;
  }
  ParsedLowerAsciiTagName parsed = {.end_pos = 0, .length = 0, .lower = {}};
  for (wtf_size_t pos = start; pos < span_size; ++pos) {
    const Char ch = span[pos];
    if (ch == '>' ||
        (tag_kind == TagKind::kStart && (ch == '/' || IsHTMLSpace(ch)))) {
      parsed.end_pos = pos;
      return parsed;
    }
    if (!IsAsciiAlphanumeric(ch) && ch != '-') {
      return std::nullopt;
    }
    if (parsed.length < parsed.lower.size()) {
      parsed.lower[parsed.length] = static_cast<LChar>(ToAsciiLower(ch));
    }
    ++parsed.length;
  }
  return std::nullopt;
}

// Skips quoted and boolean attributes of an inert start tag up to and
// including its closing '>'. Returns `std::nullopt` on unquoted values,
// malformed markup, or chunk-split attributes so `NextToken()` handles the tag.
template <class Char>
std::optional<wtf_size_t> SkipInertTagAttributes(base::span<const Char> span,
                                                 wtf_size_t pos) {
  const wtf_size_t span_size = base::checked_cast<wtf_size_t>(span.size());
  auto IsAttrErrorChar = [](Char ch) {
    return ch == '"' || ch == '\'' || ch == '<' || ch == '\0';
  };
  while (pos < span_size) {
    while (pos < span_size && (IsHTMLSpace(span[pos]) || span[pos] == '/')) {
      ++pos;
    }
    if (pos >= span_size) {
      return std::nullopt;
    }
    const Char attr_start = span[pos];
    if (IsAttrErrorChar(attr_start) || attr_start == '=') {
      return std::nullopt;
    }
    if (attr_start == '>') {
      return pos + 1;
    }
    ++pos;
    while (pos < span_size) {
      const Char ch = span[pos];
      if (IsHTMLSpace(ch) || ch == '=' || ch == '>' || ch == '/' ||
          IsAttrErrorChar(ch)) {
        break;
      }
      ++pos;
    }
    if (pos >= span_size || IsAttrErrorChar(span[pos])) {
      return std::nullopt;
    }
    while (pos < span_size && IsHTMLSpace(span[pos])) {
      ++pos;
    }
    if (pos >= span_size) {
      return std::nullopt;
    }
    if (span[pos] != '=') {
      continue;
    }
    ++pos;
    while (pos < span_size && IsHTMLSpace(span[pos])) {
      ++pos;
    }
    if (pos >= span_size) {
      return std::nullopt;
    }
    const Char quote = span[pos];
    if (quote != '"' && quote != '\'') {
      return std::nullopt;
    }
    const wtf_size_t close_quote =
        blink::Find(span, static_cast<char>(quote), pos + 1);
    if (close_quote == kNotFound) {
      return std::nullopt;
    }
    pos = close_quote + 1;
  }
  return std::nullopt;
}

template <class Char>
wtf_size_t ScanSkippableDataState(base::span<const Char> span) {
  const wtf_size_t span_size = base::checked_cast<wtf_size_t>(span.size());
  wtf_size_t pos = 0;
  wtf_size_t committed = 0;
  while (pos < span_size) {
    pos = blink::Find(span, '<', pos);
    if (pos == kNotFound) {
      return TrimTrailingCR(span, span_size);
    }
    committed = pos;
    if (pos + 1 >= span_size) {
      break;
    }
    const Char next = span[pos + 1];
    if (next == '!' || next == '?') {
      break;
    }
    if (next != '/' && !IsAsciiAlpha(next)) {
      committed = ++pos;
      continue;
    }
    const TagKind tag_kind = next == '/' ? TagKind::kEnd : TagKind::kStart;
    const std::optional<ParsedLowerAsciiTagName> parsed_tag =
        ReadLowerAsciiTagName(span, pos + (tag_kind == TagKind::kEnd ? 2 : 1),
                              tag_kind);
    if (!parsed_tag.has_value() ||
        (parsed_tag->length <= kMaxPreloadRelevantTagLen &&
         IsPreloadRelevantOrRawTextTag(
             base::span<const LChar>(parsed_tag->lower)
                 .first(parsed_tag->length)))) {
      break;
    }
    const std::optional<wtf_size_t> next_pos =
        span[parsed_tag->end_pos] == '>'
            ? parsed_tag->end_pos + 1
            : SkipInertTagAttributes(span, parsed_tag->end_pos);
    if (!next_pos.has_value()) {
      break;
    }
    committed = pos = *next_pos;
  }
  return TrimTrailingCR(span, committed);
}

template <class Char>
void AdvancePreloadSource(SegmentedString& source,
                          base::span<const Char> consumed) {
  const wtf_size_t consumed_size =
      base::checked_cast<wtf_size_t>(consumed.size());
  wtf_size_t newline_count = 0;
  wtf_size_t last_newline = 0;
  for (wtf_size_t pos = 0;
       (pos = blink::Find(consumed, '\n', pos)) != kNotFound; ++pos) {
    ++newline_count;
    last_newline = pos;
  }
  const int new_column =
      newline_count == 0
          ? source.CurrentColumn().ZeroBasedInt() +
                base::checked_cast<int>(consumed_size)
          : base::checked_cast<int>(consumed_size - (last_newline + 1));
  source.Advance(consumed_size, newline_count, new_column);
}

template <class Char>
bool SkipInertDataSpan(SegmentedString& source, base::span<const Char> span) {
  if (span.empty()) {
    return false;
  }
  const wtf_size_t consumed = ScanSkippableDataState(span);
  if (consumed > 0) {
    AdvancePreloadSource(source, span.first(consumed));
  }
  return consumed == span.size();
}

}  // namespace

bool Match(const StringImpl* impl, const QualifiedName& q_name) {
  return impl == q_name.LocalName().Impl();
}

const StringImpl* TagImplFor(const HTMLToken::DataVector& data) {
  AtomicString tag_name = data.AsAtomicString();
  const StringImpl* result = tag_name.Impl();
  if (result->IsStatic())
    return result;
  return nullptr;
}

class TokenPreloadScanner::StartTagScanner {
  STACK_ALLOCATED();

 public:
  StartTagScanner(
      const StringImpl* tag_impl,
      MediaValuesCached* media_values,
      TokenPreloadScanner::ScannerType scanner_type,
      const HashSet<String>* disabled_image_types,
      features::LcppPreloadLazyLoadImageType preload_lazy_load_image_type,
      std::optional<TokenPreloadScanner::ForeignContentType> foreign_content)
      : tag_impl_(tag_impl),
        media_values_(media_values),
        scanner_type_(scanner_type),
        disabled_image_types_(disabled_image_types),
        preload_lazy_load_image_type_(preload_lazy_load_image_type) {
    switch (preload_lazy_load_image_type_) {
      case features::LcppPreloadLazyLoadImageType::kCustomLazyLoading:
      case features::LcppPreloadLazyLoadImageType::kAll:
        use_data_src_attr_match_for_image_ = true;
        break;
      case features::LcppPreloadLazyLoadImageType::kNone:
      case features::LcppPreloadLazyLoadImageType::kNativeLazyLoading:
        use_data_src_attr_match_for_image_ = false;
        break;
    }
    // LINT.IfChange(StartTagScannerTags)
    // SVG <image> loads via href/xlink:href, not src. Handle it like <img>,
    // with the attribute mapping done in ProcessSVGHrefAttribute().
    if (foreign_content == TokenPreloadScanner::ForeignContentType::kSvg &&
        Match(tag_impl_, html_names::kImageTag)) {
      is_svg_image_ = true;
      tag_impl_ = html_names::kImgTag.LocalName().Impl();
    }
    if (RuntimeEnabledFeatures::PreloadScannerImprovementsEnabled()) {
      // SVG <script> also loads via href/xlink:href. In MathML, script is an
      // unknown element and loads nothing.
      if (foreign_content == TokenPreloadScanner::ForeignContentType::kSvg &&
          Match(tag_impl_, html_names::kScriptTag)) {
        is_svg_script_ = true;
      } else if (foreign_content ==
                     TokenPreloadScanner::ForeignContentType::kMath &&
                 Match(tag_impl_, html_names::kScriptTag)) {
        tag_impl_ = nullptr;
      }
    }
    if (Match(tag_impl_, html_names::kImgTag) ||
        Match(tag_impl_, html_names::kSourceTag) ||
        Match(tag_impl_, html_names::kLinkTag)) {
      source_size_ =
          SizesAttributeParser(media_values_, String(), nullptr).Size();
      return;
    }
    if (!Match(tag_impl_, html_names::kInputTag) &&
        !Match(tag_impl_, html_names::kScriptTag) &&
        !Match(tag_impl_, html_names::kVideoTag) &&
        !Match(tag_impl_, html_names::kStyleTag))
      tag_impl_ = nullptr;
    // LINT.ThenChange(//third_party/blink/renderer/core/html/parser/html_preload_scanner.cc:PreloadRelevantOrRawTextTags)
  }

  enum URLReplacement { kAllowURLReplacement, kDisallowURLReplacement };

  bool GetMatched() const { return matched_; }

  void ProcessAttributes(const HTMLToken::AttributeList& attributes) {
    if (!tag_impl_)
      return;
    for (const HTMLToken::Attribute& html_token_attribute : attributes) {
      AtomicString attribute_name(html_token_attribute.GetName());
      String attribute_value = html_token_attribute.Value();
      ProcessAttribute(attribute_name, attribute_value);
    }
    MaybeClearNonceForDanglingMarkup(attributes);
    PostProcessAfterAttributes();
  }

  // Mirror the dangling-markup-injection mitigation in
  // ContentSecurityPolicy::IsNonceableElement so the preload scanner cannot
  // be tricked into authorizing a speculative fetch with a hijacked nonce.
  // This is done as a separate pass after ProcessAttributes so we can skip
  // the work entirely when no nonce is present.
  void MaybeClearNonceForDanglingMarkup(
      const HTMLToken::AttributeList& attributes) {
    if (nonce_.IsNull() || nonce_.empty())
      return;
    HashSet<AtomicString> seen_names;
    for (const HTMLToken::Attribute& html_token_attribute : attributes) {
      AtomicString attribute_name(html_token_attribute.GetName());
      String attribute_value = html_token_attribute.Value();
      if (!seen_names.insert(attribute_name).is_new_entry ||
          ContentSecurityPolicy::ContainsDanglingMarkupSignal(
              attribute_name, attribute_value)) {
        SetNonce(String());
        return;
      }
    }
  }

  void PostProcessAfterAttributes() {
    if (is_svg_image_ || is_svg_script_) {
      // href takes precedence over the deprecated xlink:href.
      SetUrlToLoad(
          svg_href_value_.IsNull() ? svg_xlink_href_value_ : svg_href_value_,
          kDisallowURLReplacement);
      return;
    }
    if (Match(tag_impl_, html_names::kImgTag) ||
        (link_is_preload_ && as_attribute_value_ == "image"))
      SetUrlFromImageAttributes();
  }

  void HandlePictureSourceURL(PictureData& picture_data) {
    if (Match(tag_impl_, html_names::kSourceTag) && matched_ &&
        picture_data.source_url.empty()) {
      picture_data.source_url = srcset_image_candidate_.ToString();
      picture_data.source_size_set = source_size_set_;
      picture_data.source_size = source_size_.width;
      picture_data.picked = true;
    } else if (Match(tag_impl_, html_names::kImgTag) &&
               !picture_data.source_url.empty()) {
      SetUrlToLoad(picture_data.source_url, kAllowURLReplacement);
    }
  }

  std::unique_ptr<PreloadRequest> CreatePreloadRequest(
      const KURL& predicted_base_url,
      const PictureData& picture_data,
      const CachedDocumentParameters& document_parameters,
      const PreloadRequest::ExclusionInfo* exclusion_info,
      bool treat_links_as_in_body,
      bool is_potentially_lcp_element) {
    PreloadRequest::RequestType request_type =
        PreloadRequest::kRequestTypePreload;
    std::optional<ResourceType> type;
    if (ShouldPreconnect()) {
      request_type = PreloadRequest::kRequestTypePreconnect;
    } else {
      if (IsLinkRelPreload()) {
        request_type = PreloadRequest::kRequestTypeLinkRelPreload;
        type = ResourceTypeForLinkPreload();
        if (type == std::nullopt) {
          return nullptr;
        }
      } else if (IsLinkRelModulePreload()) {
        request_type = PreloadRequest::kRequestTypeLinkRelPreload;
        type = ResourceType::kScript;
      }
      if (!ShouldPreload(type)) {
        return nullptr;
      }
    }

    float source_size = source_size_.width;
    bool source_size_set = source_size_set_;
    if (picture_data.picked) {
      source_size_set = picture_data.source_size_set;
      source_size = picture_data.source_size;
    }
    ResourceFetcher::IsImageSet is_image_set =
        (picture_data.picked || !srcset_image_candidate_.IsEmpty())
            ? ResourceFetcher::kImageIsImageSet
            : ResourceFetcher::kImageNotImageSet;

    if (source_size_set) {
      // resource_width_ may have originally been set by an explicit width
      // attribute on an img tag but it gets overridden by sizes if present.
      resource_width_ = source_size;
    }

    if (type == std::nullopt) {
      type = GetResourceType();
    }

    // The element's 'referrerpolicy' attribute (if present) takes precedence
    // over the document's referrer policy.
    network::mojom::ReferrerPolicy referrer_policy =
        (referrer_policy_ != network::mojom::ReferrerPolicy::kDefault)
            ? referrer_policy_
            : document_parameters.referrer_policy;
    // The initiator shows up as PerformanceResourceTiming.initiatorType,
    // which is the element's local name: "image" for SVG <image>.
    auto request = PreloadRequest::CreateIfNeeded(
        is_svg_image_ ? html_names::kImageTag.LocalName()
                      : InitiatorFor(tag_impl_, link_is_modulepreload_),
        url_to_load_, predicted_base_url, type.value(), referrer_policy,
        is_image_set, exclusion_info, resource_width_, resource_height_,
        request_type);
    if (!request)
      return nullptr;

    bool is_module = (type_attribute_value_ == script_type_names::kModule);
    bool is_script = Match(tag_impl_, html_names::kScriptTag);
    bool is_img = Match(tag_impl_, html_names::kImgTag);
    if ((is_script && is_module) || IsLinkRelModulePreload()) {
      is_module = true;
      request->SetScriptType(mojom::blink::ScriptType::kModule);
    }

    request->SetCrossOrigin(cross_origin_);
    request->SetFetchPriorityHint(fetch_priority_hint_);
    request->SetNonce(nonce_);
    request->SetCharset(Charset());
    request->SetDefer(defer_);

    RenderBlockingBehavior render_blocking_behavior =
        RenderBlockingBehavior::kUnset;
    if (request_type == PreloadRequest::kRequestTypeLinkRelPreload) {
      render_blocking_behavior = RenderBlockingBehavior::kNonBlocking;
    } else if (is_script &&
               (is_module || defer_ == FetchParameters::kLazyLoad)) {
      render_blocking_behavior =
          BlockingAttribute::HasRenderToken(blocking_attribute_value_)
              ? RenderBlockingBehavior::kBlocking
              : (is_async_ ? RenderBlockingBehavior::kPotentiallyBlocking
                           : RenderBlockingBehavior::kNonBlocking);
    } else if (is_script || type == ResourceType::kCSSStyleSheet) {
      // JS here is a blocking one, as others would've been caught by the
      // previous condition.
      render_blocking_behavior =
          treat_links_as_in_body ? RenderBlockingBehavior::kInBodyParserBlocking
                                 : RenderBlockingBehavior::kBlocking;
    }
    request->SetRenderBlockingBehavior(render_blocking_behavior);

    if (type == ResourceType::kImage && is_img &&
        IsLazyLoadImageDeferable(document_parameters,
                                 is_potentially_lcp_element)) {
      return nullptr;
    }
    // Don't preload video poster if loading="lazy" is set.
    if (RuntimeEnabledFeatures::LazyLoadVideoAndAudioEnabled() &&
        type == ResourceType::kImage &&
        Match(tag_impl_, html_names::kVideoTag) &&
        loading_attr_value_ == LoadingAttributeValue::kLazy) {
      return nullptr;
    }
    // Do not set integrity metadata for <link> elements for destinations not
    // supporting SRI (crbug.com/1058045).
    // A corresponding check for non-preload-scanner code path is in
    // PreloadHelper::PreloadIfNeeded().
    // TODO(crbug.com/981419): Honor the integrity attribute value for all
    // supported preload destinations, not just the destinations that support
    // SRI in the first place.
    if (type == ResourceType::kScript || type == ResourceType::kCSSStyleSheet ||
        type == ResourceType::kFont) {
      request->SetIntegrityMetadata(integrity_metadata_);
    }

    if (scanner_type_ == ScannerType::kInsertion)
      request->SetFromInsertionScanner(true);

    return request;
  }

 private:
  void ProcessScriptAttribute(const AtomicString& attribute_name,
                              const String& attribute_value) {
    // FIXME - Don't set crossorigin multiple times.
    if (Match(attribute_name, html_names::kSrcAttr)) {
      SetUrlToLoad(attribute_value, kDisallowURLReplacement);
    } else if (Match(attribute_name, html_names::kCrossoriginAttr)) {
      SetCrossOrigin(attribute_value);
    } else if (Match(attribute_name, html_names::kNonceAttr)) {
      SetNonce(attribute_value);
    } else if (Match(attribute_name, html_names::kAsyncAttr)) {
      is_async_ = true;
      SetDefer(FetchParameters::kLazyLoad);
    } else if (Match(attribute_name, html_names::kDeferAttr)) {
      SetDefer(FetchParameters::kLazyLoad);
    } else if (!integrity_attr_set_ &&
               Match(attribute_name, html_names::kIntegrityAttr)) {
      integrity_attr_set_ = true;
      SubresourceIntegrity::ParseIntegrityAttribute(attribute_value,
                                                    integrity_metadata_);
    } else if (Match(attribute_name, html_names::kTypeAttr)) {
      type_attribute_value_ = attribute_value;
    } else if (Match(attribute_name, html_names::kLanguageAttr)) {
      language_attribute_value_ = attribute_value;
    } else if (Match(attribute_name, html_names::kNomoduleAttr)) {
      nomodule_attribute_value_ = true;
    } else if (!referrer_policy_set_ &&
               Match(attribute_name, html_names::kReferrerpolicyAttr) &&
               !attribute_value.IsNull()) {
      SetReferrerPolicy(attribute_value,
                        kDoNotSupportReferrerPolicyLegacyKeywords);
    } else if (!fetch_priority_hint_set_ &&
               Match(attribute_name, html_names::kFetchpriorityAttr)) {
      SetFetchPriorityHint(attribute_value);
    } else if (Match(attribute_name, html_names::kBlockingAttr)) {
      blocking_attribute_value_ = attribute_value;
    }
  }

  void ProcessImgAttribute(const AtomicString& attribute_name,
                           const String& attribute_value) {
    if (Match(attribute_name, html_names::kSrcAttr) && img_src_url_.IsNull()) {
      img_src_url_ = attribute_value;
    } else if (Match(attribute_name, html_names::kCrossoriginAttr)) {
      SetCrossOrigin(attribute_value);
    } else if (Match(attribute_name, html_names::kSrcsetAttr) &&
               srcset_attribute_value_.IsNull()) {
      srcset_attribute_value_ = attribute_value;
    } else if (Match(attribute_name, html_names::kSizesAttr) &&
               !source_size_set_) {
      ParseSourceSize(attribute_value);
    } else if (!referrer_policy_set_ &&
               Match(attribute_name, html_names::kReferrerpolicyAttr) &&
               !attribute_value.IsNull()) {
      SetReferrerPolicy(attribute_value, kSupportReferrerPolicyLegacyKeywords);
    } else if (!fetch_priority_hint_set_ &&
               Match(attribute_name, html_names::kFetchpriorityAttr)) {
      SetFetchPriorityHint(attribute_value);
    } else if (Match(attribute_name, html_names::kWidthAttr)) {
      HTMLDimension dimension;
      if (ParseDimensionValue(attribute_value, dimension) &&
          dimension.IsAbsolute()) {
        resource_width_ = dimension.Value();
      }
    } else if (Match(attribute_name, html_names::kHeightAttr)) {
      HTMLDimension dimension;
      if (ParseDimensionValue(attribute_value, dimension) &&
          dimension.IsAbsolute()) {
        resource_height_ = dimension.Value();
      }
    } else if (loading_attr_value_ == LoadingAttributeValue::kAuto &&
               Match(attribute_name, html_names::kLoadingAttr)) {
      loading_attr_value_ = GetLoadingAttributeValue(attribute_value);
    } else if (use_data_src_attr_match_for_image_ &&
               Match(attribute_name, html_names::kDataSrcAttr) &&
               img_src_url_.IsNull()) {
      img_src_url_ = attribute_value;
    }
  }

  void SetUrlFromImageAttributes() {
    // https://html.spec.whatwg.org/#dimension-attribute-aspect-ratio
    // resource_width_ and resource_height_ are only set for absolute values
    // of an img's width and height attributes.
    std::optional<double> default_aspect_ratio;
    if (RuntimeEnabledFeatures::SrcsetTwoDimensionalSizesEnabled() &&
        resource_width_ && resource_height_ && *resource_width_ != 0 &&
        *resource_height_ != 0) {
      default_aspect_ratio =
          static_cast<double>(*resource_width_) / *resource_height_;
    }
    srcset_image_candidate_ = BestFitSourceForSrcsetAttribute(
        media_values_->DevicePixelRatio(), source_size_, default_aspect_ratio,
        srcset_attribute_value_);
    SetUrlToLoad(
        BestFitSourceForImageAttributes(media_values_->DevicePixelRatio(),
                                        source_size_, default_aspect_ratio,
                                        img_src_url_, srcset_image_candidate_),
        kAllowURLReplacement);
  }

  void ProcessStyleAttribute(const AtomicString& attribute_name,
                             const String& attribute_value) {
    if (Match(attribute_name, html_names::kMediaAttr)) {
      matched_ &= MediaAttributeMatches(*media_values_, attribute_value);
    }
    // No need to parse the `blocking` attribute. Parser-created style elements
    // are implicitly render-blocking as long as the media attribute matches.
  }

  void ProcessLinkAttribute(const AtomicString& attribute_name,
                            const String& attribute_value) {
    // FIXME - Don't set rel/media/crossorigin multiple times.
    if (Match(attribute_name, html_names::kHrefAttr)) {
      SetUrlToLoad(attribute_value, kDisallowURLReplacement);
      // Used in SetUrlFromImageAttributes() when as=image.
      img_src_url_ = attribute_value;
    } else if (Match(attribute_name, html_names::kRelAttr)) {
      LinkRelAttribute rel(attribute_value);
      link_is_style_sheet_ =
          rel.IsStyleSheet() && !rel.IsAlternate() &&
          rel.GetIconType() == mojom::blink::FaviconIconType::kInvalid &&
          !rel.IsDNSPrefetch();
      link_is_preconnect_ = rel.IsPreconnect();
      link_is_preload_ = rel.IsLinkPreload();
      link_is_modulepreload_ = rel.IsModulePreload();
    } else if (Match(attribute_name, html_names::kMediaAttr)) {
      matched_ &= MediaAttributeMatches(*media_values_, attribute_value);
    } else if (Match(attribute_name, html_names::kCrossoriginAttr)) {
      SetCrossOrigin(attribute_value);
    } else if (Match(attribute_name, html_names::kNonceAttr)) {
      SetNonce(attribute_value);
    } else if (Match(attribute_name, html_names::kAsAttr)) {
      as_attribute_value_ = attribute_value.ToAsciiLower();
    } else if (Match(attribute_name, html_names::kTypeAttr)) {
      type_attribute_value_ = attribute_value;
    } else if (!referrer_policy_set_ &&
               Match(attribute_name, html_names::kReferrerpolicyAttr) &&
               !attribute_value.IsNull()) {
      SetReferrerPolicy(attribute_value,
                        kDoNotSupportReferrerPolicyLegacyKeywords);
    } else if (!integrity_attr_set_ &&
               Match(attribute_name, html_names::kIntegrityAttr)) {
      integrity_attr_set_ = true;
      SubresourceIntegrity::ParseIntegrityAttribute(attribute_value,
                                                    integrity_metadata_);
    } else if (Match(attribute_name, html_names::kImagesrcsetAttr) &&
               srcset_attribute_value_.IsNull()) {
      srcset_attribute_value_ = attribute_value;
    } else if (Match(attribute_name, html_names::kImagesizesAttr) &&
               !source_size_set_) {
      ParseSourceSize(attribute_value);
    } else if (!fetch_priority_hint_set_ &&
               Match(attribute_name, html_names::kFetchpriorityAttr)) {
      SetFetchPriorityHint(attribute_value);
    } else if (Match(attribute_name, html_names::kBlockingAttr)) {
      blocking_attribute_value_ = attribute_value;
    } else if (Match(attribute_name, html_names::kDisabledAttr)) {
      disabled_attr_set_ = true;
    }
  }

  void ProcessInputAttribute(const AtomicString& attribute_name,
                             const String& attribute_value) {
    // FIXME - Don't set type multiple times.
    if (Match(attribute_name, html_names::kSrcAttr)) {
      SetUrlToLoad(attribute_value, kDisallowURLReplacement);
    } else if (Match(attribute_name, html_names::kTypeAttr)) {
      input_is_image_ =
          EqualIgnoringAsciiCase(attribute_value, input_type_names::kImage);
    }
  }

  void ProcessSourceAttribute(const AtomicString& attribute_name,
                              const String& attribute_value) {
    if (Match(attribute_name, html_names::kSrcsetAttr) &&
        srcset_image_candidate_.IsEmpty()) {
      srcset_attribute_value_ = attribute_value;
      srcset_image_candidate_ = BestFitSourceForSrcsetAttribute(
          media_values_->DevicePixelRatio(), source_size_,
          /*default_aspect_ratio=*/std::nullopt, attribute_value);
    } else if (Match(attribute_name, html_names::kSizesAttr) &&
               !source_size_set_) {
      ParseSourceSize(attribute_value);
      if (!srcset_image_candidate_.IsEmpty()) {
        srcset_image_candidate_ = BestFitSourceForSrcsetAttribute(
            media_values_->DevicePixelRatio(), source_size_,
            /*default_aspect_ratio=*/std::nullopt, srcset_attribute_value_);
      }
    } else if (Match(attribute_name, html_names::kMediaAttr)) {
      // FIXME - Don't match media multiple times.
      matched_ &= MediaAttributeMatches(*media_values_, attribute_value);
    } else if (Match(attribute_name, html_names::kTypeAttr)) {
      matched_ &= HTMLImageElement::SupportedImageType(attribute_value,
                                                       disabled_image_types_);
    }
  }

  void ProcessVideoAttribute(const AtomicString& attribute_name,
                             const String& attribute_value) {
    if (Match(attribute_name, html_names::kPosterAttr)) {
      SetUrlToLoad(attribute_value, kDisallowURLReplacement);
    } else if (Match(attribute_name, html_names::kCrossoriginAttr)) {
      SetCrossOrigin(attribute_value);
    } else if (RuntimeEnabledFeatures::LazyLoadVideoAndAudioEnabled() &&
               loading_attr_value_ == LoadingAttributeValue::kAuto &&
               Match(attribute_name, html_names::kLoadingAttr)) {
      loading_attr_value_ = GetLoadingAttributeValue(attribute_value);
    }
  }

  void ProcessSVGHrefAttribute(const AtomicString& attribute_name,
                               const String& attribute_value) {
    if (Match(attribute_name, html_names::kHrefAttr)) {
      svg_href_value_ = attribute_value;
    } else if (attribute_name == "xlink:href") {
      svg_xlink_href_value_ = attribute_value;
    }
  }

  void ProcessAttribute(const AtomicString& attribute_name,
                        const String& attribute_value) {
    if (Match(attribute_name, html_names::kCharsetAttr))
      charset_ = attribute_value;

    if (is_svg_image_ || is_svg_script_) {
      ProcessSVGHrefAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kScriptTag)) {
      ProcessScriptAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kImgTag)) {
      ProcessImgAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kLinkTag)) {
      ProcessLinkAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kInputTag)) {
      ProcessInputAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kSourceTag)) {
      ProcessSourceAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kVideoTag)) {
      ProcessVideoAttribute(attribute_name, attribute_value);
    } else if (Match(tag_impl_, html_names::kStyleTag)) {
      ProcessStyleAttribute(attribute_name, attribute_value);
    }
  }

  bool IsLazyLoadImageDeferable(
      const CachedDocumentParameters& document_parameters,
      bool is_potentially_lcp_element) {
    if (document_parameters.lazy_load_image_setting ==
        LocalFrame::LazyLoadImageSetting::kDisabled) {
      return false;
    }

    // LCPP experiment in crbug.com/1498777. If the image is potentially a LCP
    // element, the scanner doesn't mark it as a deferable image regardless of
    // whether it has loading="lazy" attribute or not, in order to make the LCP
    // image load completion faster. An exception to this is "lazy load auto
    // sizes" which must defer because sizes=auto requires layout information.
    //
    // If the dry run mode is enabled, prevents the actual preload request from
    // being created.
    const bool dry_run_mode = features::kLCPPLazyLoadImagePreloadDryRun.Get();
    if (is_potentially_lcp_element && !source_size_is_auto_ && !dry_run_mode) {
      switch (document_parameters.preload_lazy_load_image_type) {
        case features::LcppPreloadLazyLoadImageType::kNativeLazyLoading:
        case features::LcppPreloadLazyLoadImageType::kCustomLazyLoading:
        case features::LcppPreloadLazyLoadImageType::kAll:
          return false;
        case features::LcppPreloadLazyLoadImageType::kNone:
          break;
      }
    }

    return loading_attr_value_ == LoadingAttributeValue::kLazy;
  }

  void SetUrlToLoad(const String& value, URLReplacement replacement) {
    // We only respect the first src/href, per HTML5:
    // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#attribute-name-state
    if (replacement == kDisallowURLReplacement && !url_to_load_.empty())
      return;
    StringView url = StripLeadingAndTrailingHtmlSpaces(value);
    if (url.empty())
      return;
    url_to_load_ = url.ToString();
  }

  const String& Charset() const {
    // FIXME: Its not clear that this if is needed, the loader probably ignores
    // charset for image requests anyway.
    if (Match(tag_impl_, html_names::kImgTag) ||
        Match(tag_impl_, html_names::kVideoTag))
      return g_empty_string;
    return charset_;
  }

  std::optional<ResourceType> ResourceTypeForLinkPreload() const {
    DCHECK(link_is_preload_);
    return PreloadHelper::GetResourceTypeFromAsAttribute(as_attribute_value_);
  }

  ResourceType GetResourceType() const {
    if (Match(tag_impl_, html_names::kScriptTag))
      return ResourceType::kScript;
    if (Match(tag_impl_, html_names::kImgTag) ||
        Match(tag_impl_, html_names::kVideoTag) ||
        (Match(tag_impl_, html_names::kInputTag) && input_is_image_))
      return ResourceType::kImage;
    if (Match(tag_impl_, html_names::kLinkTag) && link_is_style_sheet_)
      return ResourceType::kCSSStyleSheet;
    if (link_is_preconnect_)
      return ResourceType::kRaw;
    NOTREACHED();
  }

  bool ShouldPreconnect() const {
    return Match(tag_impl_, html_names::kLinkTag) && link_is_preconnect_ &&
           !url_to_load_.empty();
  }

  bool IsLinkRelPreload() const {
    return Match(tag_impl_, html_names::kLinkTag) && link_is_preload_ &&
           !url_to_load_.empty();
  }

  bool IsLinkRelModulePreload() const {
    return Match(tag_impl_, html_names::kLinkTag) && link_is_modulepreload_ &&
           !url_to_load_.empty();
  }

  bool ShouldPreloadLink(std::optional<ResourceType>& type) const {
    if (link_is_style_sheet_) {
      // Disabled stylesheets are not loaded by the tree builder either.
      if (disabled_attr_set_) {
        return false;
      }
      return type_attribute_value_.empty() ||
             MIMETypeRegistry::IsSupportedStyleSheetMIMEType(
                 ContentType(type_attribute_value_).GetType());
    } else if (link_is_preload_) {
      if (type == ResourceType::kImage) {
        return HTMLImageElement::SupportedImageType(type_attribute_value_,
                                                    disabled_image_types_);
      }
      if (type_attribute_value_.empty())
        return true;
      String type_from_attribute = ContentType(type_attribute_value_).GetType();
      if ((type == ResourceType::kFont &&
           !MIMETypeRegistry::IsSupportedFontMIMEType(type_from_attribute)) ||
          (type == ResourceType::kCSSStyleSheet &&
           !MIMETypeRegistry::IsSupportedStyleSheetMIMEType(
               type_from_attribute))) {
        return false;
      }
      return true;
    } else if (link_is_modulepreload_) {
      return true;
    }
    return false;
  }

  bool ShouldPreload(std::optional<ResourceType>& type) const {
    if (url_to_load_.empty())
      return false;
    if (!matched_)
      return false;
    if (Match(tag_impl_, html_names::kLinkTag))
      return ShouldPreloadLink(type);
    if (Match(tag_impl_, html_names::kInputTag) && !input_is_image_)
      return false;
    if (Match(tag_impl_, html_names::kScriptTag)) {
      ScriptLoader::ScriptTypeAtPrepare script_type =
          ScriptLoader::GetScriptTypeAtPrepare(type_attribute_value_,
                                               language_attribute_value_);
      switch (script_type) {
        case ScriptLoader::ScriptTypeAtPrepare::kInvalid:
          return false;

        case ScriptLoader::ScriptTypeAtPrepare::kImportMap:
          // TODO(crbug.com/922212): External import maps are not yet supported.
          return false;

        case ScriptLoader::ScriptTypeAtPrepare::kSpeculationRules:
          // TODO(crbug.com/1182803): External speculation rules are not yet
          // supported.
          return false;

        case ScriptLoader::ScriptTypeAtPrepare::kWebBundle:
          // External webbundle is not yet supported.
          return false;

        case ScriptLoader::ScriptTypeAtPrepare::kClassic:
        case ScriptLoader::ScriptTypeAtPrepare::kModule:
          if (ScriptLoader::BlockForNoModule(script_type,
                                             nomodule_attribute_value_)) {
            return false;
          }
      }
    }
    return true;
  }

  void ParseSourceSize(const String& attribute_value) {
    SizesAttributeParser sizes_parser(media_values_, attribute_value, nullptr);
    source_size_ = sizes_parser.Size();
    source_size_is_auto_ = sizes_parser.IsAuto();
    source_size_set_ = true;
  }

  void SetCrossOrigin(const String& cors_setting) {
    cross_origin_ = GetCrossOriginAttributeValue(cors_setting);
  }

  void SetReferrerPolicy(
      const String& attribute_value,
      ReferrerPolicyLegacyKeywordsSupport legacy_keywords_support) {
    referrer_policy_set_ = true;
    SecurityPolicy::ReferrerPolicyFromString(
        attribute_value, legacy_keywords_support, &referrer_policy_);
  }

  void SetFetchPriorityHint(const String& fetch_priority_hint) {
    fetch_priority_hint_set_ = true;
    fetch_priority_hint_ = GetFetchPriorityAttributeValue(fetch_priority_hint);
  }

  void SetNonce(const String& nonce) { nonce_ = nonce; }

  void SetDefer(FetchParameters::DeferOption defer) { defer_ = defer; }

  bool Defer() const { return defer_ != FetchParameters::kNoDefer; }

  const StringImpl* tag_impl_;
  String url_to_load_;
  ImageCandidate srcset_image_candidate_;
  String charset_;
  bool link_is_style_sheet_ = false;
  bool link_is_preconnect_ = false;
  bool link_is_preload_ = false;
  bool link_is_modulepreload_ = false;
  bool matched_ = true;
  bool input_is_image_ = false;
  String img_src_url_;
  String srcset_attribute_value_;
  String as_attribute_value_;
  String type_attribute_value_;
  String language_attribute_value_;
  String blocking_attribute_value_;
  AtomicString scopes_attribute_value_;
  AtomicString resources_attribute_value_;
  bool nomodule_attribute_value_ = false;
  TargetBoxSize source_size_;
  bool source_size_is_auto_ = false;
  bool source_size_set_ = false;
  FetchParameters::DeferOption defer_ = FetchParameters::kNoDefer;
  CrossOriginAttributeValue cross_origin_ = kCrossOriginAttributeNotSet;
  mojom::blink::FetchPriorityHint fetch_priority_hint_ =
      mojom::blink::FetchPriorityHint::kAuto;
  bool fetch_priority_hint_set_ = false;
  String nonce_;
  MediaValuesCached* media_values_;
  bool referrer_policy_set_ = false;
  network::mojom::ReferrerPolicy referrer_policy_ =
      network::mojom::ReferrerPolicy::kDefault;
  bool integrity_attr_set_ = false;
  bool is_async_ = false;
  bool disabled_attr_set_ = false;
  IntegrityMetadataSet integrity_metadata_;
  LoadingAttributeValue loading_attr_value_ = LoadingAttributeValue::kAuto;
  TokenPreloadScanner::ScannerType scanner_type_;
  // For explanation, see TokenPreloadScanner's declaration.
  const HashSet<String>* disabled_image_types_;
  std::optional<float> resource_width_;
  std::optional<float> resource_height_;
  features::LcppPreloadLazyLoadImageType preload_lazy_load_image_type_;
  bool use_data_src_attr_match_for_image_ = false;
  bool is_svg_image_ = false;
  bool is_svg_script_ = false;
  String svg_href_value_;
  String svg_xlink_href_value_;
};

TokenPreloadScanner::TokenPreloadScanner(
    const KURL& document_url,
    std::unique_ptr<CachedDocumentParameters> document_parameters,
    std::unique_ptr<MediaValuesCached::MediaValuesCachedData>
        media_values_cached_data,
    const ScannerType scanner_type,
    Vector<ElementLocator> locators)
    : document_url_(document_url),
      in_style_(false),
      in_picture_(false),
      in_script_(false),
      in_script_web_bundle_(false),
      seen_body_(false),
      seen_img_(false),
      document_parameters_(std::move(document_parameters)),
      media_values_cached_data_(std::move(media_values_cached_data)),
      scanner_type_(scanner_type),
      lcp_element_matcher_(std::move(locators)) {
  CHECK(document_parameters_.get());
  CHECK(media_values_cached_data_.get());
  DCHECK(document_url.IsValid());
  css_scanner_.SetReferrerPolicy(document_parameters_->referrer_policy);
}

TokenPreloadScanner::~TokenPreloadScanner() = default;

static void HandleMetaViewport(
    const String& attribute_value,
    const CachedDocumentParameters* document_parameters,
    MediaValuesCached* media_values,
    std::optional<ViewportDescription>* viewport) {
  if (!document_parameters->viewport_meta_enabled)
    return;
  ViewportDescription description(ViewportDescription::kViewportMeta);
  HTMLMetaElement::GetViewportDescriptionFromContentAttribute(
      attribute_value, description, nullptr,
      document_parameters->viewport_meta_zero_values_quirk);
  if (viewport)
    *viewport = description;
  gfx::SizeF initial_viewport(media_values->DeviceWidth(),
                              media_values->DeviceHeight());
  PageScaleConstraints constraints = description.Resolve(
      initial_viewport, document_parameters->default_viewport_min_width);
  media_values->OverrideViewportDimensions(constraints.layout_size.width(),
                                           constraints.layout_size.height());
}

static void HandleMetaReferrer(const String& attribute_value,
                               CachedDocumentParameters* document_parameters,
                               CSSPreloadScanner* css_scanner) {
  network::mojom::ReferrerPolicy meta_referrer_policy =
      network::mojom::ReferrerPolicy::kDefault;
  if (!attribute_value.empty() && !attribute_value.IsNull() &&
      SecurityPolicy::ReferrerPolicyFromString(
          attribute_value, kSupportReferrerPolicyLegacyKeywords,
          &meta_referrer_policy)) {
    document_parameters->referrer_policy = meta_referrer_policy;
  }
  css_scanner->SetReferrerPolicy(document_parameters->referrer_policy);
}

void TokenPreloadScanner::HandleMetaNameAttribute(
    const HTMLToken& token,
    MetaCHValues& meta_ch_values,
    std::optional<ViewportDescription>* viewport) {
  const HTMLToken::Attribute* name_attribute =
      token.GetAttributeItem(html_names::kNameAttr);
  if (!name_attribute)
    return;

  String name_attribute_value(name_attribute->Value());
  const HTMLToken::Attribute* content_attribute =
      token.GetAttributeItem(html_names::kContentAttr);
  if (!content_attribute)
    return;

  String content_attribute_value(content_attribute->Value());
  if (EqualIgnoringAsciiCase(name_attribute_value, "viewport")) {
    HandleMetaViewport(content_attribute_value, document_parameters_.get(),
                       EnsureMediaValues(), viewport);
    return;
  }

  if (EqualIgnoringAsciiCase(name_attribute_value, "referrer")) {
    HandleMetaReferrer(content_attribute_value, document_parameters_.get(),
                       &css_scanner_);
  }
}

void TokenPreloadScanner::Scan(const HTMLToken& token,
                               const SegmentedString& source,
                               PreloadRequestStream& requests,
                               MetaCHValues& meta_ch_values,
                               std::optional<ViewportDescription>* viewport,
                               int* csp_meta_tag_count) {
  if (!document_parameters_->do_html_preload_scanning)
    return;

  switch (token.GetType()) {
    case HTMLToken::kCharacter: {
      if (in_style_) {
        css_scanner_.Scan(token.Data(), source, requests,
                          predicted_base_element_url_, exclusion_info_.get());
      }
      if (in_script_web_bundle_) {
        ScanScriptWebBundle(token.Data(),
                            predicted_base_element_url_.IsEmpty()
                                ? document_url_
                                : predicted_base_element_url_,
                            exclusion_info_);
      }
      return;
    }
    // LINT.IfChange(TokenPreloadScannerScan)
    case HTMLToken::kEndTag: {
      const StringImpl* tag_impl = TagImplFor(token.Data());
      lcp_element_matcher_.ObserveEndTag(tag_impl);
      if (Match(tag_impl, html_names::kTemplateTag)) {
        if (template_count_) {
          // This is an end tag for a non-DSD <template> or a DSD <template>
          // that is inside a non-DSD <template>.
          --template_count_;
        } else if (dsd_count_) {
          // This is an end tag for a DSD <template> that is not inside any
          // regular <template>.
          --dsd_count_;
        }
        return;
      }
      if (template_count_) {
        return;
      }
      if (Match(tag_impl, svg_names::kSVGTag) ||
          Match(tag_impl, mathml_names::kMathTag)) {
        if (!foreign_content_stack_.empty()) {
          foreign_content_stack_.pop_back();
        }
        return;
      }
      if (Match(tag_impl, html_names::kStyleTag)) {
        if (in_style_)
          css_scanner_.Reset();
        in_style_ = false;
        return;
      }
      if (Match(tag_impl, html_names::kScriptTag)) {
        in_script_ = false;
        in_script_web_bundle_ = false;
        return;
      }
      if (Match(tag_impl, html_names::kPictureTag)) {
        in_picture_ = false;
        picture_data_.picked = false;
      }
      return;
    }
    case HTMLToken::kStartTag: {
      const StringImpl* tag_impl = TagImplFor(token.Data());
      const bool potentially_lcp_element =
          lcp_element_matcher_.ObserveStartTagAndReportMatch(tag_impl, token);
      if (potentially_lcp_element) {
        seen_potential_lcp_element_ = true;
      }

      if (Match(tag_impl, html_names::kTemplateTag)) {
        bool is_declarative_shadow_root = false;
        const HTMLToken::Attribute* shadowrootmode_attribute =
            token.GetAttributeItem(html_names::kShadowrootmodeAttr);
        if (shadowrootmode_attribute) {
          String shadowrootmode_value(shadowrootmode_attribute->Value());
          is_declarative_shadow_root =
              EqualIgnoringAsciiCase(shadowrootmode_value, "open") ||
              EqualIgnoringAsciiCase(shadowrootmode_value, "closed");
        }
        if (is_declarative_shadow_root && !template_count_) {
          // This is a <template> start tag for a DSD <template> *and* it's
          // not nested inside of a regular (non-DSD) <template>.
          ++dsd_count_;
        } else {
          // This is either a regular <template> start tag or a <template>
          // start tag for a DSD <template> that has a regular template
          // ancestor.
          ++template_count_;
        }
      }
      if (template_count_) {
        return;
      }
      if (RuntimeEnabledFeatures::PreloadScannerImprovementsEnabled() &&
          !foreign_content_stack_.empty() &&
          HTMLTreeBuilder::IsForeignContentBreakoutStartTag(
              LookupHtmlTag(token.GetName()), token)) {
        foreign_content_stack_.clear();
      }
      // The tree builder rewrites a bare <image> start tag to <img>, but not
      // inside SVG/MathML foreign content, so gate the rewrite on the stack.
      // https://html.spec.whatwg.org/multipage/parsing.html#parsing-main-inbody
      if (Match(tag_impl, svg_names::kSVGTag)) {
        if (!token.SelfClosing()) {
          foreign_content_stack_.push_back(ForeignContentType::kSvg);
        }
      } else if (Match(tag_impl, mathml_names::kMathTag)) {
        if (!token.SelfClosing()) {
          foreign_content_stack_.push_back(ForeignContentType::kMath);
        }
      } else if (foreign_content_stack_.empty() &&
                 Match(tag_impl, html_names::kImageTag)) {
        tag_impl = html_names::kImgTag.LocalName().Impl();
      }
      // Don't early return, because the StartTagScanner needs to look at these
      // too.
      if (Match(tag_impl, html_names::kStyleTag)) {
        in_style_ = true;
        css_scanner_.SetInBody(seen_img_ || seen_body_);
      }
      if (Match(tag_impl, html_names::kScriptTag)) {
        in_script_ = true;

        const HTMLToken::Attribute* type_attribute =
            token.GetAttributeItem(html_names::kTypeAttr);
        if (type_attribute &&
            ScriptLoader::GetScriptTypeAtPrepare(
                type_attribute->Value(),
                /*language_attribute_value=*/g_empty_atom) ==
                ScriptLoader::ScriptTypeAtPrepare::kWebBundle) {
          in_script_web_bundle_ = true;
        }
      }
      // Check dsd_count_ since <base> elements are not processed inside of
      // shadow DOM.
      if (Match(tag_impl, html_names::kBaseTag) && !dsd_count_) {
        // The first <base> element is the one that wins.
        if (!predicted_base_element_url_.IsEmpty())
          return;
        UpdatePredictedBaseURL(token);
        return;
      }
      // Check dsd_count_ since <meta> elements are not processed inside of
      // shadow DOM.
      if (Match(tag_impl, html_names::kMetaTag) && !dsd_count_) {
        const HTMLToken::Attribute* equiv_attribute =
            token.GetAttributeItem(html_names::kHttpEquivAttr);
        if (equiv_attribute) {
          String equiv_attribute_value(equiv_attribute->Value());
          if (EqualIgnoringAsciiCase(equiv_attribute_value,
                                     "content-security-policy")) {
            ++(*csp_meta_tag_count);
          } else if (EqualIgnoringAsciiCase(equiv_attribute_value,
                                            http_names::kAcceptCH)) {
            const HTMLToken::Attribute* content_attribute =
                token.GetAttributeItem(html_names::kContentAttr);
            if (content_attribute) {
              meta_ch_values.push_back(
                  MetaCHValue{.value = content_attribute->GetValue(),
                              .type = network::MetaCHType::HttpEquivAcceptCH,
                              .is_doc_preloader =
                                  scanner_type_ == ScannerType::kMainDocument});
            }
          } else if (EqualIgnoringAsciiCase(equiv_attribute_value,
                                            http_names::kDelegateCH)) {
            const HTMLToken::Attribute* content_attribute =
                token.GetAttributeItem(html_names::kContentAttr);
            if (content_attribute) {
              meta_ch_values.push_back(
                  MetaCHValue{.value = content_attribute->GetValue(),
                              .type = network::MetaCHType::HttpEquivDelegateCH,
                              .is_doc_preloader =
                                  scanner_type_ == ScannerType::kMainDocument});
            }
          }
          return;
        }

        HandleMetaNameAttribute(token, meta_ch_values, viewport);
      }

      if (Match(tag_impl, html_names::kBodyTag)) {
        seen_body_ = true;
      } else if (Match(tag_impl, html_names::kImgTag)) {
        seen_img_ = true;
        // Skip trying to create a preload request if we know the image is a
        // data URI, as we do not preload data URIs anyway.
        const HTMLToken::Attribute* source_attribute =
            token.GetAttributeItem(html_names::kSrcAttr);
        if (source_attribute) {
          String source_attribute_value(source_attribute->Value());
          if (source_attribute_value.StartsWithIgnoringAsciiCase("data:")) {
            return;
          }
        }
      } else if (Match(tag_impl, html_names::kPictureTag)) {
        in_picture_ = true;
        picture_data_ = PictureData();
        return;
      } else if (!IsVoidElement(tag_impl)) {
        // A non-void element may contain a subsequent <img>, which would then
        // no longer be a direct <picture> child, so stop treating the current
        // <picture> as the img's parent. Void elements cannot contain it.
        in_picture_ = false;
        picture_data_.picked = false;
      }

      MediaValuesCached* media_values = EnsureMediaValues();
      std::optional<ForeignContentType> foreign_content;
      if (!foreign_content_stack_.empty()) {
        foreign_content = foreign_content_stack_.back();
      }
      StartTagScanner scanner(
          tag_impl, media_values, scanner_type_,
          &document_parameters_->disabled_image_types,
          document_parameters_->preload_lazy_load_image_type, foreign_content);
      scanner.ProcessAttributes(token.Attributes());

      if (in_picture_ && media_values->Width()) {
        scanner.HandlePictureSourceURL(picture_data_);
      }
      if (in_style_) {
        css_scanner_.SetMediaMatches(scanner.GetMatched());
      }
      std::unique_ptr<PreloadRequest> request = scanner.CreatePreloadRequest(
          predicted_base_element_url_, picture_data_, *document_parameters_,
          exclusion_info_.get(), seen_img_ || seen_body_,
          potentially_lcp_element);
      if (request) {
        request->SetInitiatorPosition(
            TextPosition(source.CurrentLine(), source.CurrentColumn()));
        request->SetIsPotentiallyLCPElement(potentially_lcp_element);
        requests.push_back(std::move(request));
      }
      return;
    }
    // LINT.ThenChange(//third_party/blink/renderer/core/html/parser/html_preload_scanner.cc:PreloadRelevantOrRawTextTags)
    default: {
      return;
    }
  }
}

void TokenPreloadScanner::UpdatePredictedBaseURL(const HTMLToken& token) {
  DCHECK(predicted_base_element_url_.IsEmpty());
  if (const HTMLToken::Attribute* href_attribute =
          token.GetAttributeItem(html_names::kHrefAttr)) {
    KURL url(document_url_,
             StripLeadingAndTrailingHtmlSpaces(href_attribute->Value()));
    bool is_valid_base_url =
        url.IsValid() && !url.ProtocolIsData() && !url.ProtocolIsJavaScript() &&
        ContentSecurityPolicy::AllowBaseURI(
            url, document_parameters_->content_security_policy);

    predicted_base_element_url_ = is_valid_base_url ? url : KURL();
  }
}

// static
std::unique_ptr<HTMLPreloadScanner> HTMLPreloadScanner::Create(
    Document& document,
    HTMLParserOptions options,
    TokenPreloadScanner::ScannerType scanner_type) {
  Vector<ElementLocator> locators;
  if (LocalFrame* frame = document.GetFrame()) {
    if (LCPCriticalPathPredictor* lcpp = frame->GetLCPP()) {
      locators = lcpp->lcp_element_locators();
    }
  }

  return std::make_unique<HTMLPreloadScanner>(
      std::make_unique<HTMLTokenizer>(options), document.Url(),
      std::make_unique<CachedDocumentParameters>(&document),
      std::make_unique<MediaValuesCached::MediaValuesCachedData>(document),
      scanner_type, /* script_token_scanner=*/nullptr, TakePreloadFn(),
      std::move(locators));
}

// static
HTMLPreloadScanner::BackgroundPtr HTMLPreloadScanner::CreateBackground(
    HTMLDocumentParser* parser,
    HTMLParserOptions options,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    TakePreloadFn take_preload) {
  auto* document = parser->GetDocument();

  Vector<ElementLocator> locators;
  if (LocalFrame* frame = document->GetFrame()) {
    if (LCPCriticalPathPredictor* lcpp = frame->GetLCPP()) {
      locators = lcpp->lcp_element_locators();
    }
  }

  return BackgroundPtr(
      new HTMLPreloadScanner(
          std::make_unique<HTMLTokenizer>(options), document->Url(),
          std::make_unique<CachedDocumentParameters>(document),
          std::make_unique<MediaValuesCached::MediaValuesCachedData>(*document),
          TokenPreloadScanner::ScannerType::kMainDocument,
          BackgroundHTMLScanner::ScriptTokenScanner::Create(parser),
          std::move(take_preload), std::move(locators)),
      Deleter{task_runner});
}

HTMLPreloadScanner::HTMLPreloadScanner(
    std::unique_ptr<HTMLTokenizer> tokenizer,
    const KURL& document_url,
    std::unique_ptr<CachedDocumentParameters> document_parameters,
    std::unique_ptr<MediaValuesCached::MediaValuesCachedData>
        media_values_cached_data,
    const TokenPreloadScanner::ScannerType scanner_type,
    std::unique_ptr<BackgroundHTMLScanner::ScriptTokenScanner>
        script_token_scanner,
    TakePreloadFn take_preload,
    Vector<ElementLocator> locators)
    : scanner_(document_url,
               std::move(document_parameters),
               std::move(media_values_cached_data),
               scanner_type,
               std::move(locators)),
      tokenizer_(std::move(tokenizer)),
      script_token_scanner_(std::move(script_token_scanner)),
      take_preload_(std::move(take_preload)) {
  TRACE_EVENT("blink", "HTMLPreloadScanner::HTMLPreloadScanner",
              perfetto::Flow::FromPointer(this));
}

HTMLPreloadScanner::~HTMLPreloadScanner() {
  TRACE_EVENT("blink", "HTMLPreloadScanner::~HTMLPreloadScanner",
              perfetto::TerminatingFlow::FromPointer(this));
}

void HTMLPreloadScanner::AppendToEnd(const SegmentedString& source) {
  TRACE_EVENT("blink", "HTMLPreloadScanner::AppendToEnd",
              perfetto::Flow::FromPointer(this));
  source_.Append(source);
}

void TokenPreloadScanner::MaybeSkipInertMarkup(const HTMLTokenizer& tokenizer,
                                               SegmentedString& source) {
  // Hot per-token helper: callers verify and cache
  // `HTMLPreloadScannerSkipInertMarkupEnabled()` upfront.
  DCHECK(RuntimeEnabledFeatures::HTMLPreloadScannerSkipInertMarkupEnabled());
  if (!document_parameters_->do_html_preload_scanning ||
      lcp_element_matcher_.HasLocators() || in_style_ || in_script_ ||
      in_picture_ || !foreign_content_stack_.empty() ||
      !tokenizer.IsAtCleanDataStateBoundary()) {
    return;
  }
  // `SegmentedString::Advance()` always increments line numbers, so leave
  // `ExcludeLineNumbers()` substrings (e.g. `document.write()`) to
  // `NextToken()`.
  while (!source.IsEmpty() && !source.ExcludeLineNumbers() &&
         !source.IsClosed()) {
    const bool did_consume_all =
        source.IsCurrentSubstring8Bit()
            ? SkipInertDataSpan(source, source.CurrentSubstringRemainingSpan8())
            : SkipInertDataSpan(source,
                                source.CurrentSubstringRemainingSpan16());
    if (!did_consume_all) {
      break;
    }
  }
}

std::unique_ptr<PendingPreloadData> HTMLPreloadScanner::Scan(
    const KURL& starting_base_element_url) {
  auto pending_data = std::make_unique<PendingPreloadData>();

  TRACE_EVENT("blink", "HTMLPreloadScanner::scan",
              perfetto::Flow::FromPointer(this), "source_length",
              source_.length());

  // When we start scanning, our best prediction of the baseElementURL is the
  // real one!
  if (!starting_base_element_url.IsEmpty())
    scanner_.SetPredictedBaseElementURL(starting_base_element_url);

  // The script scanner needs to know whether this is the first script in the
  // chunk being scanned, since it may have different script compile behavior
  // depending on this.
  if (script_token_scanner_)
    script_token_scanner_->set_first_script_in_scan(true);

  // `BackgroundHTMLScanner::ScriptTokenScanner` observes every token from
  // `HTMLTokenizer::NextToken()`, so skip only when absent.
  const bool should_skip_inert_markup =
      !script_token_scanner_ &&
      RuntimeEnabledFeatures::HTMLPreloadScannerSkipInertMarkupEnabled();
  while (true) {
    if (should_skip_inert_markup) {
      scanner_.MaybeSkipInertMarkup(*tokenizer_, source_);
    }
    HTMLToken* token = tokenizer_->NextToken(source_);
    if (!token) {
      break;
    }
    if (token->GetType() == HTMLToken::kStartTag)
      tokenizer_->UpdateStateFor(*token);
    int csp_meta_tag_count = 0;
    scanner_.Scan(*token, source_, pending_data->requests,
                  pending_data->meta_ch_values, &pending_data->viewport,
                  &csp_meta_tag_count);
    if (script_token_scanner_)
      script_token_scanner_->ScanToken(*token);
    pending_data->csp_meta_tag_count += csp_meta_tag_count;
    token->Clear();

    if (!RuntimeEnabledFeatures::AllowPreloadingWithCSPMetaTagEnabled()) {
      // Don't preload anything if a CSP meta tag is found. We should rarely
      // find them here because the HTMLPreloadScanner is only used for the
      // synchronous parsing path.
      CHECK_GE(csp_meta_tag_count, 0);
      if (csp_meta_tag_count) {
        // Reset the tokenizer, to avoid re-scanning tokens that we are about to
        // start parsing.
        source_.Clear();
        tokenizer_->Reset();
        return pending_data;
      }
    }

    // Incrementally add preloads when scanning in the background.
    if (take_preload_ && !pending_data->requests.empty()) {
      take_preload_.Run(std::move(pending_data));
      pending_data = std::make_unique<PendingPreloadData>();
    }
  }

  pending_data->has_located_potential_lcp_element =
      scanner_.HasLocatedPotentialLcpElement();

  return pending_data;
}

void HTMLPreloadScanner::ScanInBackground(
    const String& source,
    const KURL& document_base_element_url) {
  TRACE_EVENT("blink", "HTMLPreloadScanner::ScanInBackground",
              perfetto::Flow::FromPointer(this));
  source_.Append(source);
  take_preload_.Run(Scan(document_base_element_url));
}

String HTMLPreloadScanner::SkipInertMarkupForTesting() {
  if (!script_token_scanner_ &&
      RuntimeEnabledFeatures::HTMLPreloadScannerSkipInertMarkupEnabled()) {
    scanner_.MaybeSkipInertMarkup(*tokenizer_, source_);
  }
  return source_.ToString();
}

CachedDocumentParameters::CachedDocumentParameters(Document* document) {
  DCHECK(IsMainThread());
  DCHECK(document);
  do_html_preload_scanning =
      !document->GetSettings() ||
      document->GetSettings()->GetDoHtmlPreloadScanning();
  default_viewport_min_width =
      document->GetViewportData().ViewportDefaultMinWidth();
  viewport_meta_zero_values_quirk =
      document->GetSettings() &&
      document->GetSettings()->GetViewportMetaZeroValuesQuirk();
  viewport_meta_enabled = document->GetSettings() &&
                          document->GetSettings()->GetViewportMetaEnabled();
  referrer_policy = document->GetReferrerPolicy();
  if (document->Loader() && document->Loader()->GetFrame()) {
    lazy_load_image_setting =
        document->Loader()->GetFrame()->GetLazyLoadImageSetting();
  } else {
    lazy_load_image_setting = LocalFrame::LazyLoadImageSetting::kDisabled;
  }
  const features::LcppPreloadLazyLoadImageType
      kPreloadLazyLoadImageType =
          features::kLCPCriticalPathPredictorPreloadLazyLoadImageType.Get();
  preload_lazy_load_image_type =
      preload_lazy_load_image_type_for_testing.has_value()
          ? preload_lazy_load_image_type_for_testing.value()
          : kPreloadLazyLoadImageType;
  probe::GetDisabledImageTypes(document->GetExecutionContext(),
                               &disabled_image_types);
  if (document->GetExecutionContext() &&
      document->GetExecutionContext()->GetContentSecurityPolicy()) {
    for (const auto& policy : document->GetExecutionContext()
                                  ->GetContentSecurityPolicy()
                                  ->GetParsedPolicies()) {
      content_security_policy.push_back(policy->Clone());
    }
  }
}

// static
std::optional<features::LcppPreloadLazyLoadImageType>
    CachedDocumentParameters::preload_lazy_load_image_type_for_testing =
        std::nullopt;
// static
void CachedDocumentParameters::SetLcppPreloadLazyLoadImageTypeForTesting(
    std::optional<features::LcppPreloadLazyLoadImageType> type) {
  preload_lazy_load_image_type_for_testing = type;
}

}  // namespace blink
