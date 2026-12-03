// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_stream.h"

#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/template_content_document_fragment.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/fragment_parser.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer_api.h"
#include "third_party/blink/renderer/core/streams/underlying_sink_base.h"
#include "third_party/blink/renderer/core/streams/writable_stream.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

namespace {
class HTMLSink : public UnderlyingSinkBase {
 public:
  HTMLSink(HTMLDocumentParser* parser,
           ParserRootInsertionPoint* root_insertion_point)
      : parser_(parser), root_insertion_point_(root_insertion_point) {}

  void Trace(Visitor* visitor) const override {
    UnderlyingSinkBase::Trace(visitor);
    visitor->Trace(parser_);
    visitor->Trace(root_insertion_point_);
  }

  ScriptPromise<IDLUndefined> start(ScriptState* script_state,
                                    WritableStreamDefaultController*,
                                    ExceptionState& exception_state) override {
    return ToResolvedUndefinedPromise(script_state);
  }

  ScriptPromise<IDLUndefined> write(ScriptState* script_state,
                                    ScriptValue chunk,
                                    WritableStreamDefaultController*,
                                    ExceptionState& exception_state) override {
    CHECK(parser_);
    CHECK(root_insertion_point_);
    if (chunk.V8ValueFor(script_state)->IsSymbol()) {
      Parser().StopParsing();
      exception_state.ThrowTypeError("Cannot stream symbols into HTML");
      return ToResolvedUndefinedPromise(script_state);
    }

    const String text = NativeValueTraits<IDLString>::NativeValue(
        script_state->GetIsolate(), chunk.V8ValueFor(script_state),
        exception_state);

    if (exception_state.HadException()) {
      Parser().StopParsing();
      return ToResolvedUndefinedPromise(script_state);
    }

    if (root_insertion_point_->ref_node &&
        root_insertion_point_->ref_node->parentNode() !=
            root_insertion_point_->target) {
      Parser().StopParsing();
      exception_state.ThrowDOMException(
          DOMExceptionCode::kHierarchyRequestError,
          "The ref_node is no longer a child of the target.");
      return ToResolvedUndefinedPromise(script_state);
    }

    Parser().Append(text);
    return ToResolvedUndefinedPromise(script_state);
  }

  ScriptPromise<IDLUndefined> close(ScriptState* script_state,
                                    ExceptionState&) override {
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
    resolver->SuppressDetachCheck();
    parser_->SetCloseCallback(BindOnce(
        [](ScriptPromiseResolver<IDLUndefined>* resolver) {
          resolver->Resolve();
        },
        WrapPersistent(resolver)));
    Parser().Finish();
    return resolver->Promise();
  }

  ScriptPromise<IDLUndefined> abort(ScriptState* script_state,
                                    ScriptValue reason,
                                    ExceptionState& exception_state) override {
    // https://html.spec.whatwg.org/C/#html-streaming-methods abortAlgorithm:
    // "If parser has not been aborted, then abort parser." The abort is
    // deferred if the parser is currently running, e.g. when a streamed script
    // aborts the stream while the parser resumes after a parser-blocking
    // script; the rest of the current chunk is still parsed.
    parser_->AbortFragmentParser();
    return ToResolvedUndefinedPromise(script_state);
  }

 private:
  // Append(), Finish() and StopParsing() are only exposed through the
  // DocumentParser interface.
  DocumentParser& Parser() { return *parser_; }

  Member<HTMLDocumentParser> parser_;
  Member<ParserRootInsertionPoint> root_insertion_point_;
};
}  // namespace

// static
WritableStream* HTMLStream::Create(ScriptState* script_state,
                                   ContainerNode* target,
                                   Node* ref_node,
                                   Sanitizer::Mode sanitizer_mode,
                                   const FragmentParserOptions& options,
                                   ExceptionState& exception_state) {
  CHECK(RuntimeEnabledFeatures::NewHTMLSettingMethodsEnabled());

  CHECK(!ref_node || ref_node->parentNode() == target);

  if (!target) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "Cannot stream before/after a node with a null parent");
    return nullptr;
  }

  if (IsA<HTMLTemplateElement>(target)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "Cannot stream around a direct child of a template element.");
    return nullptr;
  }

  // Script must never have access to a PseudoElement. Most DOM mutation methods
  // only reach the tree through ContainerNode::EnsurePreInsertionValidity() and
  // related checks, which CHECK against PseudoElements. The streaming parser
  // instead inserts nodes into `target` directly, bypassing those checks, so
  // CHECK here that neither the target nor the reference node is a
  // PseudoElement. Node's stream{Before,After,ReplaceWith}HTML() methods also
  // CHECK the node they're called on, since they pass its parent and sibling
  // here instead of the node itself.
  CHECK(!target->IsPseudoElement());
  CHECK(!ref_node || !ref_node->IsPseudoElement());

  const bool is_template_content =
      target->IsDocumentFragment() &&
      To<DocumentFragment>(target)->IsTemplateContent();

  if (!target->IsElementNode() && !target->IsShadowRoot() &&
      !is_template_content) {
    exception_state.ThrowDOMException(DOMExceptionCode::kHierarchyRequestError,
                                      "Cannot stream before/after a node that "
                                      "is not an element or shadow root");
    return nullptr;
  }

  if (auto* element = DynamicTo<Element>(target);
      element && element->IsScriptElement()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "Cannot stream into a script element");
    return nullptr;
  }

  const ParserContentPolicy parser_content_policy =
      options.run_scripts() == FragmentParserOptions::RunScripts::kRunScripts
          ? ParserContentPolicy::kAllowScriptingContentAndMarkAsParserInserted
          : ParserContentPolicy::kAllowScriptingContent;

  auto* root_insertion_point =
      MakeGarbageCollected<ParserRootInsertionPoint>(*target, ref_node);

  // The target was validated above to be exactly one of: an Element, a
  // ShadowRoot, or a <template>'s content DocumentFragment. Each needs a
  // context element for fragment parsing and a custom element registry for
  // constructing top-level custom elements.
  Element* context_element = nullptr;
  CustomElementRegistry* registry = nullptr;
  if (auto* element = DynamicTo<Element>(target)) {
    context_element = element;
    registry = element->customElementRegistry();
  } else if (auto* shadow = DynamicTo<ShadowRoot>(target)) {
    // A shadow root may have its own scoped registry, distinct from its host's.
    context_element = &shadow->host();
    registry = shadow->customElementRegistry();
  } else {
    CHECK(is_template_content);
    // Template contents live in the inert template document, where custom
    // elements are never constructed. Parse with the <template> element as
    // context, but deliberately leave `registry` null.
    context_element =
        static_cast<TemplateContentDocumentFragment*>(target)->Host();
  }
  CHECK(context_element);

  auto* sanitizer = options.sanitizer_init()
                        ? SanitizerAPI::CreateStreamingSanitizer(
                              sanitizer_mode, options, exception_state)
                        : nullptr;
  if (exception_state.HadException()) {
    return nullptr;
  }

  auto* parser = MakeGarbageCollected<HTMLDocumentParser>(
      target->GetDocument().createDocumentFragment(), context_element,
      parser_content_policy, ParserPrefetchPolicy::kDisallowPrefetching,
      registry, sanitizer, root_insertion_point);

  return WritableStream::CreateWithCountQueueingStrategy(
      script_state,
      MakeGarbageCollected<HTMLSink>(parser, root_insertion_point), 1);
}

}  // namespace blink
