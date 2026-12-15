// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fragment_directive/fragment_directive.h"

#include "base/metrics/histogram_functions.h"
#include "components/shared_highlighting/core/common/fragment_directives_constants.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_range_selection.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/editing/dom_selection.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fragment_directive/text_directive.h"
#include "third_party/blink/renderer/core/fragment_directive/text_fragment_selector_generator.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

// The maximum number of directives parsed from a fragment directive string.
// Each text directive requires a search over the document's text when
// invoked, so the number of directives a single navigation can request must
// be bounded.
constexpr wtf_size_t kMaxDirectivesCount = 16;

}  // namespace

FragmentDirective::FragmentDirective(Document& owner_document)
    : owner_document_(&owner_document) {}
FragmentDirective::~FragmentDirective() = default;

// static
StringView FragmentDirective::StripFragmentDirective(
    const StringView& fragment) {
  if (fragment.empty()) {
    return fragment;
  }
  wtf_size_t start_pos =
      fragment.find(shared_highlighting::kFragmentsUrlDelimiter);
  if (start_pos == kNotFound) {
    return fragment;
  }
  return fragment.substr(0, start_pos);
}

KURL FragmentDirective::ConsumeFragmentDirective(const KURL& url) {
  // Strip the fragment directive from the URL fragment. E.g. "#id:~:text=a"
  // --> "#id". See https://github.com/WICG/scroll-to-text-fragment.
  StringView fragment = url.FragmentIdentifier();
  wtf_size_t start_pos =
      fragment.find(shared_highlighting::kFragmentsUrlDelimiter);

  last_navigation_had_fragment_directive_ = start_pos != kNotFound;
  fragment_directive_string_length_ = 0;
  if (!last_navigation_had_fragment_directive_)
    return url;

  StringView fragment_directive(
      fragment, start_pos + shared_highlighting::kFragmentsUrlDelimiterLength);

  KURL new_url = url;
  if (start_pos == 0)
    new_url.RemoveFragmentIdentifier();
  else
    new_url.SetFragmentIdentifier(fragment.substr(0, start_pos).ToString());

  fragment_directive_string_length_ = fragment_directive.length();
  ParseDirectives(fragment_directive);

  return new_url;
}

void FragmentDirective::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
  visitor->Trace(directives_);
  visitor->Trace(owner_document_);
}

const HeapVector<Member<Directive>>& FragmentDirective::items() const {
  return directives_;
}

void DisposeTemporaryRange(Range* range) {
  if (range) {
    range->Dispose();
  }
}

ScriptPromise<SelectorDirective> FragmentDirective::createSelectorDirective(
    ScriptState* state,
    const V8UnionRangeOrSelection* arg) {
  if (ExecutionContext::From(state)->IsContextDestroyed())
    return EmptyPromise();

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<SelectorDirective>>(state);

  // Access the promise first to ensure it is created so that the proper state
  // can be changed when it is resolved or rejected.
  auto promise = resolver->Promise();

  Range* range = nullptr;

  bool is_content_type_selection =
      arg->GetContentType() == V8UnionRangeOrSelection::ContentType::kSelection;
  if (is_content_type_selection) {
    DomSelection* selection = arg->GetAsSelection();
    if (selection->rangeCount() == 0) {
      resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                       "Selection must contain a range");
      return promise;
    }

    range = selection->getRangeAt(0, ASSERT_NO_EXCEPTION);
  } else {
    DCHECK_EQ(arg->GetContentType(),
              V8UnionRangeOrSelection::ContentType::kRange);
    range = arg->GetAsRange();
  }

  if (!range || range->collapsed()) {
    resolver->RejectWithDOMException(
        DOMExceptionCode::kNotSupportedError,
        "RangeOrSelector must be non-null and non-collapsed");
    if (is_content_type_selection) {
      DisposeTemporaryRange(range);
    }
    return promise;
  }

  if (range->OwnerDocument() != owner_document_) {
    resolver->RejectWithDOMException(
        DOMExceptionCode::kWrongDocumentError,
        "RangeOrSelector must be from this document");
    if (is_content_type_selection) {
      DisposeTemporaryRange(range);
    }
    return promise;
  }

  LocalFrame* frame = range->OwnerDocument().GetFrame();
  if (!frame) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     "Document must be attached to frame");
    if (is_content_type_selection) {
      DisposeTemporaryRange(range);
    }
    return promise;
  }

  EphemeralRangeInFlatTree ephemeral_range(range);
  RangeInFlatTree* range_in_flat_tree = MakeGarbageCollected<RangeInFlatTree>(
      ephemeral_range.StartPosition(), ephemeral_range.EndPosition());

  auto* generator = MakeGarbageCollected<TextFragmentSelectorGenerator>(frame);
  generator->Generate(
      *range_in_flat_tree,
      BindOnce(
          [](ScriptPromiseResolver<SelectorDirective>* resolver,
             TextFragmentSelectorGenerator* generator,
             const RangeInFlatTree* range, const TextFragmentSelector& selector,
             shared_highlighting::LinkGenerationError error) {
            if (selector.Type() ==
                TextFragmentSelector::SelectorType::kInvalid) {
              resolver->RejectWithDOMException(
                  DOMExceptionCode::kOperationError,
                  "Failed to generate selector for the given range");
              return;
            }
            TextDirective* dom_text_directive =
                MakeGarbageCollected<TextDirective>(selector);
            dom_text_directive->DidFinishMatching(range);
            resolver->Resolve(dom_text_directive);
          },
          WrapPersistent(resolver), WrapPersistent(generator),
          WrapPersistent(range_in_flat_tree)));

  if (is_content_type_selection) {
    DisposeTemporaryRange(range);
  }
  return promise;
}

void FragmentDirective::ParseDirectives(const StringView& fragment_directive) {
  Vector<StringView> directive_strings = fragment_directive.Split('&');

  HeapVector<Member<Directive>> new_directives;
  HashSet<String> text_directives;
  for (const auto& directive_string : directive_strings) {
    if (RuntimeEnabledFeatures::ScrollToTextFragmentDirectiveLimitEnabled() &&
        new_directives.size() >= kMaxDirectivesCount) {
      break;
    }

    if (directive_string.starts_with("text=")) {
      String value = directive_string.substr(5).ToString();
      if (value.empty() ||
          !text_directives.insert(value.ToAsciiLower()).is_new_entry) {
        continue;
      }

      if (TextDirective* text_directive = TextDirective::Create(value)) {
        new_directives.push_back(text_directive);
      }
    }
  }

  base::UmaHistogramExactLinear("Blink.FragmentDirective.DirectiveCount",
                                new_directives.size(), kMaxDirectivesCount + 1);

  directives_ = std::move(new_directives);
}

}  // namespace blink
