// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/parser/fragment_parser.h"

#include "base/metrics/histogram_macros.h"
#include "base/timer/elapsed_timer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_parse_html_unsafe_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_sanitizer_sanitizerconfig_sanitizerpresets.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_sethtmlunsafeoptions_trustedhtmlparseroptions.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry_assignment.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser_fastpath.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer_api.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_html_parser_options.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/perfetto/include/perfetto/tracing/event_context.h"

namespace blink {

namespace {

void LogFastPathParserTotalTime(base::TimeDelta parse_time) {
  // The time needed to parse is typically < 1ms (even at the 99%).
  UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
      "Blink.HTMLFastPathParser.TotalParseTime2", parse_time,
      base::Microseconds(1), base::Milliseconds(10), 100);
}

DocumentFragment* ParseHTMLFragmentInternal(
    const String& markup,
    Element* context_element,
    ParserContentPolicy parser_content_policy,
    FragmentParserConfig::ParseDeclarativeShadowRoots parse_declarative_shadows,
    FragmentParserConfig::ForceHtml force_html,
    FragmentParserConfig::AllowFastPath allow_fast_path,
    CustomElementRegistry* registry,
    ExceptionState& exception_state,
    StreamingSanitizer* sanitizer) {
  DCHECK(context_element);
  const HTMLTemplateElement* template_element =
      DynamicTo<HTMLTemplateElement>(*context_element);
  if (template_element) {
    if (!template_element->GetExecutionContext()) {
      return nullptr;
    }
    registry = nullptr;
  }

  Document& document =
      template_element ? context_element->GetDocument().EnsureTemplateDocument()
                       : context_element->GetDocument();
  DocumentFragment* fragment = DocumentFragment::Create(document);
  document.setAllowDeclarativeShadowRoots(
      parse_declarative_shadows ==
      FragmentParserConfig::ParseDeclarativeShadowRoots::kParse);

  if (IsA<HTMLDocument>(document) ||
      force_html == FragmentParserConfig::ForceHtml::kForce) {
    Document& owner_doc = context_element->GetDocument();
    const bool is_detached_doc = !owner_doc.GetFrame();
    TRACE_EVENT_BEGIN("blink", "ParseHTMLFragment", "size", markup.length(),
                      "is_detached_doc", is_detached_doc,
                      [&](perfetto::EventContext ctx) {
                        HTMLDocumentParser::AddHtmlContentTraceAnnotations(
                            ctx, &owner_doc, markup, context_element);
                      });
    bool log_tag_stats = false;
    base::ElapsedTimer parse_timer;
    HTMLFragmentParsingBehaviorSet parser_behavior;
    if (parse_declarative_shadows ==
        FragmentParserConfig::ParseDeclarativeShadowRoots::kParse) {
      parser_behavior.Put(HTMLFragmentParsingBehavior::kIncludeShadowRoots);
    }
    const bool parsed_fast_path =
        !sanitizer &&
        allow_fast_path == FragmentParserConfig::AllowFastPath::kAllow &&
        TryParsingHTMLFragment(markup, document, *fragment, *context_element,
                               parser_content_policy, parser_behavior,
                               &log_tag_stats);
    if (parsed_fast_path) {
      fragment->SetHoldsUnnotifiedChildren(true);
      fragment->ParserFinishedBuildingDocumentFragment(
          DocumentFragment::ShouldNotifyInsertedNodes::kSkip);
      // If parsed by fast path, no upgrade will be happening so we can simply
      // set the custom element registry to the new elements to keep track.
      // We attempt to optimize the registry setting by checking if the
      // newly-created elements are using the same registry as the tree scope.
      // If they're the same, we don't need to set registry on the descendants
      // as the descendants can look up the registry from tree scope like usual.
      if (registry != context_element->GetTreeScope().customElementRegistry()) {
        for (Element& element : ElementTraversal::DescendantsOf(*fragment)) {
          element.SetCustomElementRegistry(
              CustomElementRegistryAssignment::ResolveNullableRegistry(
                  registry,
                  CustomElementRegistryAssignment::NullRegistryFallback::kWait));
        }
      }
      LogFastPathParserTotalTime(parse_timer.Elapsed());
      TRACE_EVENT_END("blink", "parsed_fast_path", true);
#if DCHECK_IS_ON()
      // As a sanity check for the fast-path, create another fragment using
      // the full parser and compare the results. Skip this when "blink"
      // tracing is enabled so traces on DCHECK builds do not incur a 5x
      // slow-path re-parse or emit duplicate HTMLDocumentParser::append slices.
      // See https://bugs.chromium.org/p/chromium/issues/detail?id=1407201
      // for details.
      bool blink_tracing_enabled = false;
      TRACE_EVENT_CATEGORY_GROUP_ENABLED("blink", &blink_tracing_enabled);
      if (!blink_tracing_enabled) {
        DocumentFragment* fragment2 = DocumentFragment::Create(document);
        fragment2->ParseHTML(markup, context_element, registry,
                             parser_content_policy, sanitizer);
        DCHECK_EQ(CreateMarkup(fragment), CreateMarkup(fragment2))
            << " supplied value " << markup;
        DCHECK(fragment->isEqualNode(fragment2));
      }
#endif
      return fragment;
    }
    fragment = DocumentFragment::Create(document);
    fragment->ParseHTML(markup, context_element, registry,
                        parser_content_policy, sanitizer);
    LogFastPathParserTotalTime(parse_timer.Elapsed());
    if (log_tag_stats &&
        RuntimeEnabledFeatures::InnerHTMLParserFastpathLogFailureEnabled()) {
      LogTagsForUnsupportedTagTypeFailure(*fragment);
    }
    TRACE_EVENT_END("blink", "parsed_fast_path", false);
    return fragment;
  }

  CHECK(!sanitizer);
  bool was_valid = fragment->ParseXML(markup, context_element, exception_state,
                                      parser_content_policy);
  if (!was_valid) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kSyntaxError,
        "The provided markup is invalid XML, and "
        "therefore cannot be inserted into an XML "
        "document.");
    return nullptr;
  }
  return fragment;
}

inline void RemoveElementPreservingChildren(DocumentFragment* fragment,
                                            HTMLElement* element) {
  Node* next_child = nullptr;
  for (Node* child = element->firstChild(); child; child = next_child) {
    next_child = child->nextSibling();
    element->RemoveChild(child);
    fragment->InsertBefore(child, element);
  }
  fragment->RemoveChild(element);
}

bool HasNonEmptySanitizer(
    const V8UnionSanitizerOrSanitizerConfigOrSanitizerPresets* sanitizer) {
  if (!sanitizer) {
    return false;
  }
  if (sanitizer->IsSanitizerConfig()) {
    return !Sanitizer::IsEmpty(sanitizer->GetAsSanitizerConfig());
  }
  // Explicit Sanitizer instances (e.g., `new Sanitizer()`) and presets always
  // require vetting by the default policy when Trusted Types are enforced.
  return true;
}

}  // namespace

FragmentParserOptions::FragmentParserOptions(TrustedHTMLParserOptions* options)
    : trust_mode_(TrustMode::kTrusted),
      run_scripts_((options->runScripts() &&
                    RuntimeEnabledFeatures::SetHTMLCanRunScriptsEnabled())
                       ? RunScripts::kRunScripts
                       : RunScripts::kDontRunScripts),
      sanitizer_init_(
          options->EffectiveSanitizer()
              ? MakeGarbageCollected<
                    V8UnionSanitizerOrSanitizerConfigOrSanitizerPresets>(
                    options->EffectiveSanitizer())
              : nullptr) {}

FragmentParserOptions::FragmentParserOptions(SetHTMLUnsafeOptions* options)
    : run_scripts_((options->runScripts() &&
                    RuntimeEnabledFeatures::SetHTMLCanRunScriptsEnabled())
                       ? RunScripts::kRunScripts
                       : RunScripts::kDontRunScripts),
      sanitizer_init_(options->getSanitizerOr(nullptr)),
      requires_default_policy_(run_scripts_ == RunScripts::kRunScripts ||
                               HasNonEmptySanitizer(sanitizer_init_)) {}

FragmentParserOptions::FragmentParserOptions(ParseHTMLUnsafeOptions* options)
    : sanitizer_init_(options->getSanitizerOr(nullptr)),
      requires_default_policy_(HasNonEmptySanitizer(sanitizer_init_)) {}

FragmentParserOptions::FragmentParserOptions(SetHTMLOptions* options)
    : sanitizer_init_(options->sanitizer()) {}

// static
FragmentParserOptions FragmentParserOptions::From(
    const V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options) {
  switch (options->GetContentType()) {
    case V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions::ContentType::
        kSetHTMLUnsafeOptions:
      return FragmentParserOptions(options->GetAsSetHTMLUnsafeOptions());
    case V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions::ContentType::
        kTrustedHTMLParserOptions:
      return FragmentParserOptions(options->GetAsTrustedHTMLParserOptions());
  }
}

// static
FragmentParserConfig FragmentParserConfig::ForContainer(ContainerNode* context,
                                                        Sanitizer::Mode mode) {
  CHECK(context->IsElementNode() || context->IsShadowRoot());
  return {.sanitizer_mode = mode,
          .parse_declarative_shadows =
              FragmentParserConfig::ParseDeclarativeShadowRoots::kParse,
          .force_html = FragmentParserConfig::ForceHtml::kForce,
          .context_element = context->IsElementNode()
                                 ? To<Element>(context)
                                 : &To<ShadowRoot>(context)->host(),
          .registry = context->IsElementNode()
                          ? To<Element>(context)->customElementRegistry()
                          : To<ShadowRoot>(context)->customElementRegistry()};
}

DocumentFragment* ParseHTMLFragment(const String& markup,
                                    const FragmentParserConfig& config,
                                    FragmentParserOptions options,
                                    ExceptionState& exception_state) {
  if (exception_state.HadException()) {
    return nullptr;
  }

  const ParserContentPolicy content_policy =
      options.run_scripts() == FragmentParserOptions::RunScripts::kRunScripts
          ? kAllowScriptingContentAndDoNotMarkAlreadyStarted
          : kAllowScriptingContent;

  StreamingSanitizer* streaming_sanitizer =
      SanitizerAPI::CreateStreamingSanitizer(config.sanitizer_mode, options,
                                             exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }

  if (streaming_sanitizer &&
      !SanitizerAPI::AllowMutatingRootElement(config.sanitizer_mode,
                                              config.context_element)) {
    return nullptr;
  }

  DocumentFragment* fragment = ParseHTMLFragmentInternal(
      markup, config.context_element, content_policy,
      config.parse_declarative_shadows, config.force_html,
      config.allow_fast_path, config.registry, exception_state,
      streaming_sanitizer);

  if (exception_state.HadException()) {
    return nullptr;
  }
  return fragment;
}

DocumentFragment* CreateContextualFragment(const String& html,
                                           Element* element,
                                           const FragmentParserOptions& options,
                                           ExceptionState& exception_state) {
  if (exception_state.HadException()) {
    return nullptr;
  }

  // Use null registry to create fragment if the context element is a
  // template element as the container of the document fragment will be a
  // document fragment without browsing context.
  CustomElementRegistry* registry = IsA<HTMLTemplateElement>(element)
                                        ? nullptr
                                        : element->customElementRegistry();

  DocumentFragment* fragment = blink::ParseHTMLFragment(
      html,
      {
          .allow_fast_path = FragmentParserConfig::AllowFastPath::kDisallow,
          .interface_name = trusted_types_names::kRange,
          .property_name = trusted_types_names::kCreateContextualFragment,
          .context_element = element,
          .registry = registry,
      },
      options, exception_state);

  if (!fragment) {
    return nullptr;
  }

  // We need to pop <html> and <body> elements and remove <head> to
  // accommodate folks passing complete HTML documents to make the
  // child of an element.
  Node* next_node = nullptr;
  for (Node* child = fragment->firstChild(); child; child = next_node) {
    next_node = child->nextSibling();
    if (IsA<HTMLHtmlElement>(child) || IsA<HTMLHeadElement>(child) ||
        IsA<HTMLBodyElement>(child)) {
      auto* child_element = To<HTMLElement>(child);
      if (Node* first_child = child_element->firstChild()) {
        next_node = first_child;
      }
      RemoveElementPreservingChildren(fragment, child_element);
    }
  }

  return fragment;
}

}  // namespace blink
