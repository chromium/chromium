/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/parser/html_construction_site.h"

#include <algorithm>
#include <optional>
#include <ranges>
#include <utility>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/notreached.h"
#include "third_party/blink/renderer/core/dom/active_template_mutation_scope.h"
#include "third_party/blink/renderer/core/dom/comment.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/document_type.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/dom/patch_marker_map.h"
#include "third_party/blink/renderer/core/dom/processing_instruction.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/template_content_document_fragment.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/throw_on_dynamic_markup_insertion_count_incrementer.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/html/custom/ce_reactions_scope.h"
#include "third_party/blink/renderer/core/html/custom/custom_element.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_definition.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_descriptor.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry.h"
#include "third_party/blink/renderer/core/html/forms/form_associated.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_plugin_element.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/atomic_html_token.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_reentry_permit.h"
#include "third_party/blink/renderer/core/html/parser/html_stack_item.h"
#include "third_party/blink/renderer/core/html/parser/html_token.h"
#include "third_party/blink/renderer/core/html/parser/patch.h"
#include "third_party/blink/renderer/core/html_element_factory.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/loader/frame_loader.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer.h"
#include "third_party/blink/renderer/core/script/ignore_destructive_write_count_incrementer.h"
#include "third_party/blink/renderer/core/svg/svg_script_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_isolate_data.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "v8/include/v8-isolate.h"

namespace blink {

namespace {

// TODO(b/592597065): Fold this helper into its call sites when
// HTMLParserFastElementInsert is removed.
HTMLStackItem* CreateStackItem(
    ContainerNode* node,
    AtomicHTMLToken* token,
    const AtomicString& namespace_uri = html_names::xhtmlNamespaceURI) {
  if (RuntimeEnabledFeatures::HTMLParserFastElementInsertEnabled()) {
    return HTMLStackItem::CreateWithoutAttributes(node, token, namespace_uri);
  }
  return HTMLStackItem::Create(node, token, namespace_uri);
}

}  // namespace

void HTMLConstructionSite::SetAttributes(Element* element,
                                         AtomicHTMLToken* token) {
  if (!is_scripting_content_allowed_) {
    element->StripScriptingAttributes(token->Attributes());
  }
  // If a synchronous custom element constructor already ran on `element`, it
  // may have manipulated attributes, children, or tree connectivity, so
  // ParserSetAttributes() is no longer safe. Only elements still in a
  // pre-construction state (`kUncustomized` or `kUndefined`) can use
  // ParserSetAttributes(). This only happens for customized built-in elements
  // (is="...") in InsertHTMLHtmlStartTagBeforeHTML and InsertScriptElement,
  // and can be removed if customized built-in elements are removed.
  switch (element->GetCustomElementState()) {
    case CustomElementState::kUncustomized:
    case CustomElementState::kUndefined:
      element->ParserSetAttributes(token->Attributes());
      break;
    case CustomElementState::kPreCustomized:
    case CustomElementState::kCustom:
    case CustomElementState::kFailed:
      for (const auto& attribute : token->Attributes()) {
        element->setAttribute(attribute.GetName(), attribute.Value());
      }
      break;
  }
  if (token->HasDuplicateAttribute()) {
    // UseCounter is not free, and only the first call matters. Only call to it
    // if necessary.
    if (!reported_duplicate_attribute_) {
      reported_duplicate_attribute_ = true;
      UseCounter::Count(element->GetDocument(),
                        WebFeature::kDuplicatedAttribute);
    }
    element->SetHasDuplicateAttributes();
  }
}

static bool HasImpliedEndTag(const HTMLStackItem* item) {
  switch (item->GetHTMLTag()) {
    case html_names::HTMLTag::kDd:
    case html_names::HTMLTag::kDt:
    case html_names::HTMLTag::kLi:
    case html_names::HTMLTag::kOption:
    case html_names::HTMLTag::kOptgroup:
    case html_names::HTMLTag::kP:
    case html_names::HTMLTag::kRb:
    case html_names::HTMLTag::kRp:
    case html_names::HTMLTag::kRt:
    case html_names::HTMLTag::kRTC:
      return item->IsHTMLNamespace();
    default:
      return false;
  }
}

static inline WhitespaceMode RecomputeWhiteSpaceMode(
    const StringView& string_view) {
  DCHECK(!string_view.empty());
  if (UNSAFE_TODO(string_view[0]) != '\n') {
    return string_view.IsAllSpecialCharacters<IsHTMLSpace<UChar>>()
               ? WhitespaceMode::kAllWhitespace
               : WhitespaceMode::kNotAllWhitespace;
  }

  return VisitCharacters(string_view, [](auto chars) {
    WhitespaceMode result = WhitespaceMode::kNewlineThenWhitespace;
    for (auto ch : chars.subspan(1u)) {
      if (ch == ' ') [[likely]] {
        continue;
      } else if (IsHTMLSpecialWhitespace(ch)) {
        result = WhitespaceMode::kAllWhitespace;
      } else {
        return WhitespaceMode::kNotAllWhitespace;
      }
    }
    return result;
  });
}

enum class RecomputeMode {
  kDontRecompute,
  kRecomputeIfNeeded,
};

namespace {

enum class BufferOwnership {
  kKeep,
  kRelease,
};

WhitespaceMode CombineWhitespaceModes(WhitespaceMode current,
                                      WhitespaceMode added) {
  if (current == WhitespaceMode::kNotAllWhitespace ||
      added == WhitespaceMode::kNotAllWhitespace) {
    return WhitespaceMode::kNotAllWhitespace;
  }
  if (current == WhitespaceMode::kWhitespaceUnknown ||
      added == WhitespaceMode::kWhitespaceUnknown) {
    return WhitespaceMode::kWhitespaceUnknown;
  }
  // Joining two whitespace segments (including two kNewlineThenWhitespace
  // segments) is all whitespace, never a single leading newline + spaces.
  return WhitespaceMode::kAllWhitespace;
}

}  // namespace

// Strings composed entirely of whitespace are likely to be repeated. Turn them
// into AtomicString so we share a single string for each.
static String CheckWhitespaceAndConvertToString(
    StringBuilder& string,
    WhitespaceMode whitespace_mode,
    RecomputeMode recompute_mode,
    BufferOwnership buffer_ownership) {
  switch (whitespace_mode) {
    case WhitespaceMode::kNewlineThenWhitespace:
      DCHECK(NewlineThenWhitespaceStringsTable::IsNewlineThenWhitespaces(
          StringView(string)));
      if (string.length() < NewlineThenWhitespaceStringsTable::kTableSize) {
        return NewlineThenWhitespaceStringsTable::GetStringForLength(
            string.length());
      }
      [[fallthrough]];
    case WhitespaceMode::kAllWhitespace:
      return buffer_ownership == BufferOwnership::kRelease
                 ? string.ToAtomicString().GetString()
                 : StringView(string).ToAtomicString().GetString();
    case WhitespaceMode::kNotAllWhitespace:
      // Other strings are pretty random and unlikely to repeat.
      return buffer_ownership == BufferOwnership::kRelease
                 ? string.ReleaseString()
                 : StringView(string).ToString();
    case WhitespaceMode::kWhitespaceUnknown:
      DCHECK_EQ(RecomputeMode::kRecomputeIfNeeded, recompute_mode);
      return CheckWhitespaceAndConvertToString(
          string, RecomputeWhiteSpaceMode(StringView(string)),
          RecomputeMode::kDontRecompute, buffer_ownership);
  }
}

static String TryCanonicalizeString(StringBuilder& string,
                                    WhitespaceMode mode,
                                    BufferOwnership buffer_ownership) {
  return CheckWhitespaceAndConvertToString(
      string, mode, RecomputeMode::kRecomputeIfNeeded, buffer_ownership);
}

void HTMLConstructionSite::Insert(
    InsertionLocation location,
    Node* child,
    std::optional<V8MutationRecordActiveTemplateStatus::Enum>
        active_template_status,
    ActiveTemplateInvocation* active_template_invocation) {
  if (!location.IsValid()) {
    return;
  }
  // https://html.spec.whatwg.org/multipage/parsing.html#appropriate-place-for-inserting-a-node
  // 3. If the adjusted insertion location is inside a template element, let it
  // instead be inside the template element's template contents, after its last
  // child (if any).
  if (auto* template_element =
          DynamicTo<HTMLTemplateElement>(*location.parent)) {
    auto* patch = template_element->GetPatch();
    if (patch && !patch->IsExternal()) {
      patch->Apply(location);
    } else {
      location.parent = template_element->InsertionTarget();
      location.next_child = nullptr;
    }
    // If the Document was detached in the middle of parsing, The template
    // element won't be able to initialize its contents, so bail out.
    if (!location.parent) {
      return;
    }
  }

  V8MutationRecordActiveTemplateStatus::Enum status =
      active_template_status.value_or(
          V8MutationRecordActiveTemplateStatus::Enum::kUpdate);
  ActiveTemplateInvocation* invocation =
      active_template_status ? active_template_invocation
                             : CurrentActiveTemplateInvocation(child);

  // https://html.spec.whatwg.org/C/#insert-a-foreign-element
  // 3.1, (3) Push (pop) an element queue
  const bool should_use_try_catch =
      !RuntimeEnabledFeatures::HTMLParserFastElementInsertEnabled();
  auto HasNoPendingException = [&]() {
    v8::Isolate* isolate = child->GetDocument().GetAgent().isolate();
    return !isolate->HasPendingException() || isolate->IsExecutionTerminating();
  };
  {
    std::optional<CEReactionsScope> reactions;
    if (should_use_try_catch) {
      reactions.emplace(child->GetDocument().GetAgent().isolate());
    } else {
      // ParserInsertBefore and ParserAppendChild do not take an ExceptionState
      // or leave a pending V8 exception, so omit v8::TryCatch while keeping the
      // reaction scope active.
      DCHECK(HasNoPendingException());
      reactions.emplace(CEReactionsScope::kNoTryCatch);
    }
    ActiveTemplateMutationScope template_scope(status, invocation);
    if (location.next_child) {
      location.parent->ParserInsertBefore(child, *location.next_child);
    } else {
      location.parent->ParserAppendChild(child);
    }
  }
  DCHECK(should_use_try_catch || HasNoPendingException());
}

// See https://github.com/whatwg/html/pull/12709
// Direct children of the Document or disconnected nodes cannot be removed.
// This state can change during parser operations, e.g. by iframe pagehide
// events. Returns true if the child was removed.
static inline bool RemoveChildIfValidForRemoval(ContainerNode* parent,
                                                Node* child) {
  auto* parent_doc = DynamicTo<Document>(parent);
  if ((parent_doc && parent_doc->documentElement()) ||
      child->ContainsIncludingHostElements(*parent)) {
    if (child->parentNode()) {
      child->parentNode()->ParserRemoveChild(*child);
    }
    return true;
  }
  return false;
}

void HTMLConstructionSite::PendingText::Clear() {
  parent.Clear();
  next_child.Clear();
  string_builder.Clear();
  whitespace_mode = WhitespaceMode::kWhitespaceUnknown;
}

void HTMLConstructionSite::PendingText::Append(
    ContainerNode* new_parent,
    Node* new_next_child,
    const StringView& new_string,
    WhitespaceMode new_whitespace_mode) {
  if (new_string.empty()) {
    return;
  }
  // Hot parser loop: keep as DCHECKs.
  DCHECK(!parent || parent == new_parent);
  parent = new_parent;
  DCHECK(!next_child || next_child == new_next_child);
  next_child = new_next_child;
  whitespace_mode =
      string_builder.empty()
          ? new_whitespace_mode
          : CombineWhitespaceModes(whitespace_mode, new_whitespace_mode);
  string_builder.Append(new_string);
}

void HTMLConstructionSite::PendingText::AppendFast(
    ContainerNode* new_parent,
    Node* new_next_child,
    const StringView& new_string,
    WhitespaceMode new_whitespace_mode) {
  // Hot parser loop: keep as DCHECKs (matching PendingText::Append).
  DCHECK(!new_string.empty());
  DCHECK(!parent || parent == new_parent);
  parent = new_parent;
  DCHECK(!next_child || next_child == new_next_child);
  next_child = new_next_child;

  if (string_builder.empty()) {
    const wtf_size_t len = new_string.length();
    const UChar first =
        new_string.Is8Bit() ? new_string.Span8()[0] : new_string.Span16()[0];
    if (len < NewlineThenWhitespaceStringsTable::kTableSize &&
        (new_whitespace_mode == WhitespaceMode::kNewlineThenWhitespace ||
         (new_whitespace_mode == WhitespaceMode::kWhitespaceUnknown &&
          first == '\n' &&
          NewlineThenWhitespaceStringsTable::IsNewlineThenWhitespaces(
              new_string)))) {
      DCHECK(NewlineThenWhitespaceStringsTable::IsNewlineThenWhitespaces(
          new_string));
      string_builder.Append(
          NewlineThenWhitespaceStringsTable::GetStringForLength(len));
      whitespace_mode = WhitespaceMode::kNewlineThenWhitespace;
      return;
    }
    if (!IsHTMLSpace(first)) {
      new_whitespace_mode = WhitespaceMode::kNotAllWhitespace;
    }
    string_builder.Append(new_string);
    whitespace_mode = new_whitespace_mode;
    return;
  }

  string_builder.Append(new_string);
  whitespace_mode =
      CombineWhitespaceModes(whitespace_mode, new_whitespace_mode);
}

void HTMLConstructionSite::FlushPendingText() {
  if (pending_text_.IsEmpty()) {
    return;
  }

  StringBuilder& string = pending_text_.string_builder;
  if (string.empty() || !pending_text_.parent) {
    pending_text_.Discard();
    return;
  }

  InsertionLocation location = AdjustInsertionLocation(
      {pending_text_.parent.Get(), pending_text_.next_child.Get()});
  if (!location.IsValid()) {
    pending_text_.Discard();
    return;
  }

  const bool should_release_pending_text =
      RuntimeEnabledFeatures::HTMLParserReleasePendingTextEnabled();
  String text = TryCanonicalizeString(string, pending_text_.whitespace_mode,
                                      should_release_pending_text
                                          ? BufferOwnership::kRelease
                                          : BufferOwnership::kKeep);
  if (should_release_pending_text) {
    // ReleaseString() may have already emptied `string_builder`, so clear
    // unconditionally (also prevents re-entrant flushing during insert).
    pending_text_.Clear();
  }
  Text* child = Text::Create(location.parent->GetDocument(), std::move(text));
  Node* previous_child = location.next_child
                             ? location.next_child->previousSibling()
                             : location.parent->lastChild();
  if (auto* previous_text = DynamicTo<Text>(previous_child)) {
    ActiveTemplateMutationScope template_scope(
        V8MutationRecordActiveTemplateStatus::Enum::kUpdate,
        CurrentActiveTemplateInvocation());
    previous_text->ParserAppendData(child->data());
  } else {
    Insert(location, child);
  }
  if (!should_release_pending_text) {
    pending_text_.Discard();
  }
}

bool HTMLConstructionSite::ShouldInsertChild(const InsertionLocation& location,
                                             Node* child) {
  if (!location.IsValid()) {
    return false;
  }
  auto* parent_doc = DynamicTo<Document>(location.parent);
  if ((!parent_doc || parent_doc->documentElement()) && sanitizer_) {
    if (!sanitizer_->Sanitize(child)) {
      return false;
    }
  }
  return true;
}

Sanitizer::Action HTMLConstructionSite::CheckSanitizerAction(Node* node) const {
  if (!sanitizer_) {
    return Sanitizer::Action::kKeep;
  }
  return sanitizer_->CheckSanitizerAction(node);
}

Sanitizer::Action HTMLConstructionSite::SanitizeAndReturnAction(
    Node* node) const {
  if (!sanitizer_) {
    return Sanitizer::Action::kKeep;
  }
  return sanitizer_->SanitizeAndReturnAction(node);
}

ActiveTemplateInvocation* HTMLConstructionSite::CurrentActiveTemplateInvocation(
    Node* node_being_inserted) const {
  if (open_elements_.OpenTemplates().empty() ||
      !RuntimeEnabledFeatures::MutationObserverActiveTemplateEnabled()) {
    return nullptr;
  }
  for (const auto& item : std::views::reverse(open_elements_.OpenTemplates())) {
    if (node_being_inserted && item->GetNode() == node_being_inserted) {
      continue;
    }
    auto* template_element = DynamicTo<HTMLTemplateElement>(item->GetNode());
    if (!template_element) {
      continue;
    }
    if (Patch* patch = template_element->GetPatch()) {
      if (!patch->IsExternal()) {
        return patch->invocation();
      }
      return nullptr;
    }
    if (!template_element->IsShadowRootModeTemplate()) {
      return nullptr;
    }
  }
  return nullptr;
}

void HTMLConstructionSite::Attach(
    InsertionLocation location,
    Node* child,
    bool self_closing,
    std::optional<V8MutationRecordActiveTemplateStatus::Enum>
        active_template_status,
    ActiveTemplateInvocation* active_template_invocation) {
  auto* element = DynamicTo<Element>(child);
  DCHECK(is_scripting_content_allowed_ || !element ||
         !element->IsScriptElement());
  DCHECK(PluginContentIsAllowed(parser_content_policy_) ||
         !IsA<HTMLPlugInElement>(child));

  // Add as a sibling of the parent if we have reached the maximum depth
  // allowed.
  if (open_elements_.StackDepth() > kMaximumHTMLParserDOMTreeDepth + 1 &&
      location.parent->parentNode()) {
    UseCounter::Count(OwnerDocumentForCurrentNode(),
                      WebFeature::kMaximumHTMLParserDOMTreeDepthHit);
    location.parent = location.parent->parentNode();
  }

  DCHECK(location.parent);
  InsertionLocation adjusted_location = AdjustInsertionLocation(location);
  if (!ShouldInsertChild(adjusted_location, child)) {
    return;
  }

  FlushPendingText();
  if (RuntimeEnabledFeatures::HTMLParserTrackOpenElementsEnabled()) {
    // Mark the element as being parsed before inserting it so InsertedInto()
    // (and IdTargetObserver callbacks) can distinguish open parser elements
    // from complete ones.
    if (element) {
      element->BeginParsingChildren();
    }
    Insert(adjusted_location, child, active_template_status,
           active_template_invocation);
    if (element && self_closing) {
      element->FinishParsingChildren();
    }
  } else {
    Insert(adjusted_location, child, active_template_status,
           active_template_invocation);
    if (element) {
      element->BeginParsingChildren();
      if (self_closing) {
        element->FinishParsingChildren();
      }
    }
  }
}

void HTMLConstructionSite::AttachOrFosterParent(Node* child,
                                                HTMLStackItem* item,
                                                bool self_closing) {
  const bool should_foster_parent = ShouldFosterParent();
  const InsertionLocation location = CurrentInsertionLocation();

  if (item) {
    open_elements_.Push(item);
  }

  if (should_foster_parent) {
    FosterParent(child);
  } else {
    Attach(location, child, self_closing);
  }
}

void HTMLConstructionSite::AttachOrFosterParent(HTMLStackItem* item) {
  DCHECK(item);
  AttachOrFosterParent(item->GetNode(), item);
}

HTMLConstructionSite::HTMLConstructionSite(
    HTMLParserReentryPermit* reentry_permit,
    Document& document,
    ParserContentPolicy parser_content_policy,
    ContainerNode* fragment_target,
    Element* context_element,
    CustomElementRegistry* registry,
    StreamingSanitizer* sanitizer,
    ParserRootInsertionPoint* root_insertion_point)
    : reentry_permit_(reentry_permit),
      document_(&document),
      attachment_root_(fragment_target && fragment_target->IsDocumentFragment()
                           ? fragment_target
                           : static_cast<ContainerNode*>(&document)),
      context_element_(context_element),
      root_insertion_point_(root_insertion_point),
      parser_content_policy_(parser_content_policy),
      is_scripting_content_allowed_(
          ScriptingContentIsAllowed(parser_content_policy)),
      is_parsing_fragment_(fragment_target),
      redirect_attach_to_foster_parent_(false),
      in_quirks_mode_(document.InQuirksMode()),
      custom_element_registry_(registry),
      sanitizer_(sanitizer) {
  DCHECK(document_->IsHTMLDocument() || document_->IsXHTMLDocument() ||
         is_parsing_fragment_);

  DCHECK_EQ(!fragment_target, !context_element);
  if (fragment_target) {
    DCHECK_EQ(document_, &fragment_target->GetDocument());
    DCHECK_EQ(in_quirks_mode_, fragment_target->GetDocument().InQuirksMode());
    if (!context_element->GetDocument().IsTemplateDocument() &&
        (!RuntimeEnabledFeatures::CorrectTemplateFormParsingEnabled() ||
         !IsA<HTMLTemplateElement>(context_element))) {
      form_ = Traversal<HTMLFormElement>::FirstAncestorOrSelf(*context_element);
    }
  }
}

HTMLConstructionSite::~HTMLConstructionSite() {
  // Currently we assume that text will never be the last token in the document
  // and that we'll always queue some additional task to cause it to flush.
  DCHECK(pending_text_.IsEmpty());
}

void HTMLConstructionSite::Trace(Visitor* visitor) const {
  visitor->Trace(reentry_permit_);
  visitor->Trace(document_);
  visitor->Trace(attachment_root_);
  visitor->Trace(context_element_);
  visitor->Trace(root_insertion_point_);
  visitor->Trace(head_);
  visitor->Trace(form_);
  visitor->Trace(open_elements_);
  visitor->Trace(active_formatting_elements_);
  visitor->Trace(pending_text_);
  visitor->Trace(custom_element_registry_);
  visitor->Trace(sanitizer_);
  visitor->Trace(fragment_patch_markers_);
}

void HTMLConstructionSite::Detach() {
  // FIXME: We'd like to ASSERT here that we're canceling and not just
  // discarding text that really should have made it into the DOM earlier, but
  // there doesn't seem to be a nice way to do that.
  pending_text_.Discard();
  document_ = nullptr;
  attachment_root_ = nullptr;
  context_element_ = nullptr;
  fragment_patch_markers_ = nullptr;
}

HTMLFormElement* HTMLConstructionSite::TakeForm() {
  return form_.Release();
}

void HTMLConstructionSite::InsertHTMLHtmlStartTagBeforeHTML(
    AtomicHTMLToken* token) {
  DCHECK(document_);
  HTMLHtmlElement* element;
  const auto* is_attribute = token->GetIsAttributeItem();
  bool sanitizer_allows_is_attribute =
      is_attribute &&
      (!sanitizer_ || sanitizer_->AllowIsAttribute(html_names::kHTMLTag));
  if (is_attribute && sanitizer_allows_is_attribute) {
    element = To<HTMLHtmlElement>(document_->CreateElement(
        html_names::kHTMLTag, GetCreateElementFlags(), is_attribute->Value(),
        CustomElementRegistry::DefaultRegistry(*document_)));
    if (!attachment_root_) {
      return;
    }
  } else {
    element = MakeGarbageCollected<HTMLHtmlElement>(*document_);
  }
  SetAttributes(element, token);
  // SetAttributes() may call setAttribute() on a connected element, which can
  // synchronously run script (e.g., via blur events) and detach the parser.
  if (!attachment_root_) {
    return;
  }
  Attach(attachment_root_, element);
  open_elements_.PushHTMLHtmlElement(CreateStackItem(element, token));
  element->InsertedByParser();
}

void HTMLConstructionSite::MergeAttributesFromTokenIntoElement(
    AtomicHTMLToken* token,
    Element* element) {
  if (token->Attributes().empty()) {
    return;
  }

  for (const auto& token_attribute : token->Attributes()) {
    if (element->AttributesWithoutUpdate().FindIndex(
            token_attribute.GetName()) == kNotFound) {
      element->setAttribute(token_attribute.GetName(), token_attribute.Value());
    }
  }

  if (sanitizer_) {
    sanitizer_->Sanitize(element);
  }

  element->HideNonce();
}

void HTMLConstructionSite::InsertHTMLHtmlStartTagInBody(
    AtomicHTMLToken* token) {
  // Fragments do not have a root HTML element, so any additional HTML elements
  // encountered during fragment parsing should be ignored.
  if (is_parsing_fragment_) {
    return;
  }

  MergeAttributesFromTokenIntoElement(token, open_elements_.HtmlElement());
}

void HTMLConstructionSite::InsertHTMLBodyStartTagInBody(
    AtomicHTMLToken* token) {
  MergeAttributesFromTokenIntoElement(token, open_elements_.BodyElement());
  // The customelementregistry attribute detection in CreateElement does not
  // apply here because this path does not call CreateElement. This method is
  // called when a <body> start tag is encountered while a body element already
  // exists on the open elements stack (e.g., an implicit body was created by
  // DefaultForAfterHead). In that case, the parser only merges attributes onto
  // the existing body element rather than creating a new one, so we must
  // handle the customelementregistry attribute explicitly.
  if (token->HasCustomElementRegistryAttribute()) {
    Element* body = open_elements_.BodyElement();
    body->SetCustomElementRegistry(CustomElementRegistryAssignment::Wait());
    if (document_) {
      document_->SetScopedCustomElementRegistryUsed();
    }
  }
}

void HTMLConstructionSite::SetDefaultCompatibilityMode() {
  if (is_parsing_fragment_) {
    return;
  }
  SetCompatibilityMode(Document::kQuirksMode);
}

void HTMLConstructionSite::SetCompatibilityMode(
    Document::CompatibilityMode mode) {
  in_quirks_mode_ = (mode == Document::kQuirksMode);
  document_->SetCompatibilityMode(mode);
}

void HTMLConstructionSite::SetCompatibilityModeFromDoctype(
    html_names::HTMLTag tag,
    const String& public_id,
    const String& system_id) {
  // There are three possible compatibility modes:
  // Quirks - quirks mode emulates WinIE and NS4. CSS parsing is also relaxed in
  // this mode, e.g., unit types can be omitted from numbers.
  // Limited Quirks - This mode is identical to no-quirks mode except for its
  // treatment of line-height in the inline box model.
  // No Quirks - no quirks apply. Web pages will obey the specifications to the
  // letter.

  DCHECK(document_->IsHTMLDocument() || document_->IsXHTMLDocument());

  // Check for Quirks Mode.
  if (tag != html_names::HTMLTag::kHTML ||
      public_id.StartsWithIgnoringAsciiCase(
          "+//Silmaril//dtd html Pro v0r11 19970101//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//AdvaSoft Ltd//DTD HTML 3.0 asWedit + extensions//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//AS//DTD HTML 3.0 asWedit + extensions//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML 2.0 Level 1//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML 2.0 Level 2//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML 2.0 Strict Level 1//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML 2.0 Strict Level 2//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 2.0 Strict//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 2.0//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 2.1E//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 3.0//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 3.2 Final//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 3.2//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML 3//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML Level 0//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML Level 1//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML Level 2//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML Level 3//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML Strict Level 0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML Strict Level 1//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML Strict Level 2//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//IETF//DTD HTML Strict Level 3//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML Strict//") ||
      public_id.StartsWithIgnoringAsciiCase("-//IETF//DTD HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Metrius//DTD Metrius Presentational//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 2.0 HTML Strict//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 2.0 HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 2.0 Tables//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 3.0 HTML Strict//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 3.0 HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Microsoft//DTD Internet Explorer 3.0 Tables//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Netscape Comm. Corp.//DTD HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Netscape Comm. Corp.//DTD Strict HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//O'Reilly and Associates//DTD HTML 2.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//O'Reilly and Associates//DTD HTML Extended 1.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//O'Reilly and Associates//DTD HTML Extended Relaxed 1.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//SoftQuad Software//DTD HoTMetaL PRO "
          "6.0::19990601::extensions to HTML 4.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//SoftQuad//DTD HoTMetaL PRO "
          "4.0::19971010::extensions to HTML 4.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Spyglass//DTD HTML 2.0 Extended//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//SQ//DTD HTML 2.0 HoTMetaL + extensions//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Sun Microsystems Corp.//DTD HotJava HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//Sun Microsystems Corp.//DTD HotJava Strict HTML//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD HTML 3 1995-03-24//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3C//DTD HTML 3.2 Draft//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3C//DTD HTML 3.2 Final//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3C//DTD HTML 3.2//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3C//DTD HTML 3.2S Draft//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD HTML 4.0 Frameset//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD HTML 4.0 Transitional//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD HTML Experimental 19960712//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD HTML Experimental 970421//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3C//DTD W3 HTML//") ||
      public_id.StartsWithIgnoringAsciiCase("-//W3O//DTD W3 HTML 3.0//") ||
      EqualIgnoringAsciiCase(public_id,
                             "-//W3O//DTD W3 HTML Strict 3.0//EN//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//WebTechs//DTD Mozilla HTML 2.0//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//WebTechs//DTD Mozilla HTML//") ||
      EqualIgnoringAsciiCase(public_id, "-/W3C/DTD HTML 4.0 Transitional/EN") ||
      EqualIgnoringAsciiCase(public_id, "HTML") ||
      EqualIgnoringAsciiCase(
          system_id,
          "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd") ||
      (system_id.empty() && public_id.StartsWithIgnoringAsciiCase(
                                "-//W3C//DTD HTML 4.01 Frameset//")) ||
      (system_id.empty() && public_id.StartsWithIgnoringAsciiCase(
                                "-//W3C//DTD HTML 4.01 Transitional//"))) {
    SetCompatibilityMode(Document::kQuirksMode);
    return;
  }

  // Check for Limited Quirks Mode.
  if (public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD XHTML 1.0 Frameset//") ||
      public_id.StartsWithIgnoringAsciiCase(
          "-//W3C//DTD XHTML 1.0 Transitional//") ||
      (!system_id.empty() && public_id.StartsWithIgnoringAsciiCase(
                                 "-//W3C//DTD HTML 4.01 Frameset//")) ||
      (!system_id.empty() && public_id.StartsWithIgnoringAsciiCase(
                                 "-//W3C//DTD HTML 4.01 Transitional//"))) {
    SetCompatibilityMode(Document::kLimitedQuirksMode);
    return;
  }

  // Otherwise we are No Quirks Mode.
  SetCompatibilityMode(Document::kNoQuirksMode);
}

void HTMLConstructionSite::ProcessEndOfFile() {
  DCHECK(CurrentNode());
  FlushPendingText();
  OpenElements()->PopAll();
}

void HTMLConstructionSite::FinishedParsing() {
  FlushPendingText();
  document_->FinishedParsing();
}

void HTMLConstructionSite::InsertDoctype(AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::DOCTYPE);

  const String& public_id =
      StringImpl::Create8BitIfPossible(token->PublicIdentifier());
  const String& system_id =
      StringImpl::Create8BitIfPossible(token->SystemIdentifier());
  auto* doctype = MakeGarbageCollected<DocumentType>(
      document_, token->GetName(), public_id, system_id);
  Attach(attachment_root_, doctype);

  // DOCTYPE nodes are only processed when parsing fragments w/o
  // contextElements, which never occurs.  However, if we ever chose to support
  // such, this code is subtly wrong, because context-less fragments can
  // determine their own quirks mode, and thus change parsing rules (like <p>
  // inside <table>).  For now we ASSERT that we never hit this code in a
  // fragment, as changing the owning document's compatibility mode would be
  // wrong.
  DCHECK(!is_parsing_fragment_);
  if (is_parsing_fragment_) {
    return;
  }

  if (token->ForceQuirks()) {
    SetCompatibilityMode(Document::kQuirksMode);
  } else {
    SetCompatibilityModeFromDoctype(token->GetHTMLTag(), public_id, system_id);
  }
}

namespace {
ProcessingInstruction* CreateProcessingInstructionFromToken(
    AtomicHTMLToken* token,
    Document& document) {
  UseCounter::CountWebDXFeature(document,
                                WebDXFeature::kHtmlProcessingInstructions);
  return MakeGarbageCollected<ProcessingInstruction>(
      document, token->ProcessingInstructionTarget(),
      token->ProcessingInstructionData());
}
}  // namespace

HTMLConstructionSite::InsertionLocation
HTMLConstructionSite::CurrentInsertionLocation() {
  return InsertionLocation{CurrentNode(), nullptr};
}

// Returns true if `item` is an open element that the sanitizer replaces with
// its children, so that nodes parsed under it are hoisted to its parent. A
// <template> has no light-tree children: its parsed content is dropped along
// with it, matching Sanitizer::ReplaceWithChildren for already-parsed trees.
static bool IsUnwrappedBySanitizer(StreamingSanitizer* sanitizer,
                                   HTMLStackItem* item) {
  return item && item->IsElementNode() && item->NextItemInStack() &&
         !IsA<HTMLTemplateElement>(item->GetNode()) &&
         sanitizer->CheckSanitizerAction(item->GetNode()) ==
             Sanitizer::Action::kReplaceWithChildren;
}

HTMLConstructionSite::InsertionLocation
HTMLConstructionSite::AdjustInsertionLocation(InsertionLocation location) {
  if (root_insertion_point_ && root_insertion_point_->IsAborted()) {
    return {nullptr, nullptr};
  }
  if (IsEmpty()) {
    return location;
  }
  if (sanitizer_) {
    for (HTMLStackItem* parent_item =
             open_elements_.Find(DynamicTo<Element>(location.parent));
         IsUnwrappedBySanitizer(sanitizer_.Get(), parent_item);
         parent_item = parent_item->NextItemInStack()) {
      if (parent_item->IsReplacedWithChildren()) {
        location = {parent_item->ReplacedInsertionParent(),
                    parent_item->ReplacedInsertionNextChild()};
        break;
      }
      location.parent = parent_item->NextItemInStack()->GetNode();
    }
  }

  if (location.parent != open_elements_.RootNode() || !root_insertion_point_) {
    return location;
  }

  CHECK(RuntimeEnabledFeatures::NewHTMLSettingMethodsEnabled());
  if (!root_insertion_point_->CheckValid()) {
    return {nullptr, nullptr};
  }
  location.parent = root_insertion_point_->target.Get();
  location.next_child = root_insertion_point_->ref_node.Get();
  return location;
}

void HTMLConstructionSite::AttachProcessingInstruction(
    InsertionLocation location,
    ProcessingInstruction* pi) {
  Attach(location, pi);
  if (RuntimeEnabledFeatures::HTMLPatchingMarkerMapEnabled() &&
      is_parsing_fragment_ && !root_insertion_point_ && pi->parentNode() &&
      !pi->IsInTreeScope() && !pi->PatchMarkerName().empty()) {
    if (!fragment_patch_markers_) {
      fragment_patch_markers_ = MakeGarbageCollected<PatchMarkerMap>();
    }
    fragment_patch_markers_->Add(*pi);
  }
}

std::optional<const PatchMarkerMap*>
HTMLConstructionSite::FragmentPatchMarkersForLookup() const {
  if (!RuntimeEnabledFeatures::HTMLPatchingMarkerMapEnabled() ||
      !is_parsing_fragment_ || root_insertion_point_) {
    return std::nullopt;
  }
  return fragment_patch_markers_.Get();
}

void HTMLConstructionSite::InsertProcessingInstruction(AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kProcessingInstruction);
  AttachProcessingInstruction(CurrentInsertionLocation(),
                              CreateProcessingInstructionFromToken(
                                  token, OwnerDocumentForCurrentNode()));
}

void HTMLConstructionSite::InsertProcessingInstructionOnDocument(
    AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kProcessingInstruction);
  AttachProcessingInstruction(
      {attachment_root_, nullptr},
      CreateProcessingInstructionFromToken(token, *document_));
}

void HTMLConstructionSite::InsertProcessingInstructionOnHTMLHtmlElement(
    AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kProcessingInstruction);
  AttachProcessingInstruction(
      {open_elements_.RootNode(), nullptr},
      CreateProcessingInstructionFromToken(token, *document_));
}

void HTMLConstructionSite::InsertComment(AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kComment);
  auto comment = token->Comment();
  Comment& comment_node =
      *Comment::Create(OwnerDocumentForCurrentNode(), comment);
  Attach(CurrentInsertionLocation(), &comment_node);
}

void HTMLConstructionSite::InsertCommentOnDocument(AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kComment);
  DCHECK(document_);
  Attach(attachment_root_, Comment::Create(*document_, token->Comment()));
}

void HTMLConstructionSite::InsertCommentOnHTMLHtmlElement(
    AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kComment);
  ContainerNode* parent = open_elements_.RootNode();
  Attach(parent, Comment::Create(parent->GetDocument(), token->Comment()));
}

void HTMLConstructionSite::InsertHTMLHeadElement(AtomicHTMLToken* token) {
  DCHECK(!ShouldFosterParent());
  Element* head = CreateElement(token, html_names::xhtmlNamespaceURI);
  head_ = CreateStackItem(head, token);
  Attach(CurrentInsertionLocation(), head_->GetElement());
  open_elements_.PushHTMLHeadElement(head_);
}

void HTMLConstructionSite::InsertHTMLBodyElement(AtomicHTMLToken* token) {
  DCHECK(!ShouldFosterParent());
  Element* body = CreateElement(token, html_names::xhtmlNamespaceURI);
  Attach(CurrentInsertionLocation(), body);
  open_elements_.PushHTMLBodyElement(CreateStackItem(body, token));
  if (document_) {
    document_->WillInsertBody();
  }
}

void HTMLConstructionSite::InsertHTMLFormElement(
    AtomicHTMLToken* token,
    bool is_demoted,
    bool is_parsing_template_contents) {
  auto* form_element =
      To<HTMLFormElement>(CreateElement(token, html_names::xhtmlNamespaceURI));
  if (!is_parsing_template_contents) {
    form_ = form_element;
  }
  if (is_demoted) {
    UseCounter::Count(OwnerDocumentForCurrentNode(),
                      WebFeature::kDemotedFormElement);
  }
  HTMLStackItem* item = CreateStackItem(form_element, token);
  AttachOrFosterParent(item);
}

void HTMLConstructionSite::InsertHTMLTemplateElement(
    AtomicHTMLToken* token,
    String declarative_shadow_root_mode) {
  // Regardless of whether a declarative shadow root is being attached, the
  // template element is always created. If the template is a valid declarative
  // Shadow Root (has a valid attribute value and parent element), then the
  // template is only added to the stack of open elements, but is not attached
  // to the DOM tree.
  bool is_customized_builtin = false;
  auto* template_element = To<HTMLTemplateElement>(CreateElement(
      token, html_names::xhtmlNamespaceURI, &is_customized_builtin));

  AtomicString patch_target =
      template_element->FastGetAttribute(html_names::kForAttr);

  if (sanitizer_ &&
      (!declarative_shadow_root_mode.IsNull() || !patch_target.IsNull())) {
    bool ok = sanitizer_->Sanitize(template_element);
    if (!ok ||
        !template_element->FastHasAttribute(html_names::kShadowrootmodeAttr)) {
      declarative_shadow_root_mode = String();
    }
    if (!ok || !template_element->FastHasAttribute(html_names::kForAttr)) {
      patch_target = g_null_atom;
    }
  }

  bool should_attach_template = true;

  if (!declarative_shadow_root_mode.IsNull() &&
      IsA<Element>(open_elements_.TopStackItem()->GetNode()) &&
      CheckSanitizerAction(open_elements_.TopStackItem()->GetNode()) !=
          Sanitizer::Action::kReplaceWithChildren) {
    auto focus_delegation = template_element->FastHasAttribute(
                                html_names::kShadowrootdelegatesfocusAttr)
                                ? FocusDelegation::kDelegateFocus
                                : FocusDelegation::kNone;

    // The `shadowrootslotassignment` content attribute selects between
    // "named" (default) and "manual". Any other value resolves to "named".
    bool use_manual_slot_assignment =
        RuntimeEnabledFeatures::ShadowRootSlotAssignmentEnabled() &&
        EqualIgnoringAsciiCase(template_element->FastGetAttribute(
                                   html_names::kShadowrootslotassignmentAttr),
                               keywords::kManual);
    auto slot_assignment_mode = use_manual_slot_assignment
                                    ? SlotAssignmentMode::kManual
                                    : SlotAssignmentMode::kNamed;

    bool serializable = template_element->FastHasAttribute(
        html_names::kShadowrootserializableAttr);
    bool clonable =
        template_element->FastHasAttribute(html_names::kShadowrootclonableAttr);
    Element* host = open_elements_.TopStackItem()->GetElement();
    AtomicString reference_target =
        RuntimeEnabledFeatures::ShadowRootReferenceTargetEnabled(
            host->GetDocument().GetExecutionContext())
            ? template_element->FastGetAttribute(
                  html_names::kShadowrootreferencetargetAttr)
            : g_null_atom;
    AtomicString adopted_stylesheets = template_element->FastGetAttribute(
        html_names::kShadowrootadoptedstylesheetsAttr);
    bool waiting_for_scoped_registry = template_element->FastHasAttribute(
        html_names::kShadowrootcustomelementregistryAttr);

    bool success = host->AttachDeclarativeShadowRoot(
        *template_element, declarative_shadow_root_mode, focus_delegation,
        slot_assignment_mode, serializable, clonable, adopted_stylesheets,
        reference_target, waiting_for_scoped_registry);
    // If the shadow root attachment fails, e.g. if the host element isn't a
    // valid shadow host, then we leave should_attach_template true, so that
    // a "normal" template element gets attached to the DOM tree.
    if (success) {
      DCHECK(host->AuthorShadowRoot());
      UseCounter::Count(host->GetDocument(),
                        WebFeature::kStreamingDeclarativeShadowDOM);
      should_attach_template = false;
      template_element->SetOverrideInsertionTarget(*host->AuthorShadowRoot());
    }
  }

  HTMLStackItem* stack_item = CreateStackItem(template_element, token);

  if (!should_attach_template) {
    open_elements_.Push(stack_item);
    return;
  }
  if (!patch_target.IsNull()) {
    FlushPendingText();
  }
  auto unadjusted_insertion_location = CurrentInsertionLocation();
  auto current_insertion_location =
      AdjustInsertionLocation(unadjusted_insertion_location);
  open_elements_.Push(stack_item);
  if (!current_insertion_location.IsValid()) {
    return;
  }

  // The content policy for an external fragment follows the enclosing parser:
  // editing/clipboard parsers disallow scripting content altogether, fragment
  // parsers (innerHTML etc.) keep scripts but never run them, and the main
  // document parser runs them as parser-inserted.
  ParserContentPolicy patch_content_policy;
  if (!is_scripting_content_allowed_) {
    patch_content_policy = kDisallowScriptingAndPluginContent;
  } else if (ShouldMarkScriptAlreadyStarted()) {
    patch_content_policy = kAllowScriptingContent;
  } else {
    patch_content_policy = kAllowScriptingContentAndMarkAsParserInserted;
  }
  if (Patch* patch = Patch::Prepare(
          current_insertion_location.parent, context_element_.Get(),
          patch_target, *template_element, is_customized_builtin,
          sanitizer_.Get(), patch_content_policy,
          FragmentPatchMarkersForLookup(),
          is_parsing_fragment_ ? nullptr : document_.Get())) {
    UseCounter::Count(OwnerDocumentForCurrentNode(), WebFeature::kHTMLPatching);
    template_element->SetPatch(patch);

    if (!patch->IsExternal()) {
      return;
    }

    CHECK(RuntimeEnabledFeatures::DeclarativeFragmentEnabled());
    Attach(unadjusted_insertion_location, template_element);
    return;
  }

  const bool has_external_src =
      RuntimeEnabledFeatures::DeclarativeFragmentEnabled() &&
      !template_element->FastGetAttribute(html_names::kSrcAttr).empty();
  if (!patch_target.empty() && !has_external_src &&
      RuntimeEnabledFeatures::MutationObserverActiveTemplateEnabled()) {
    ContainerNode* target_parent = current_insertion_location.parent;
    while (auto* tmpl = DynamicTo<HTMLTemplateElement>(target_parent)) {
      Patch* outer_patch = tmpl->GetPatch();
      target_parent = (outer_patch && !outer_patch->IsExternal())
                          ? outer_patch->parent()
                          : tmpl->InsertionTarget();
    }
    ActiveTemplateInvocation* abort_invocation =
        ActiveTemplateInvocation::Create(template_element, target_parent);
    Attach(unadjusted_insertion_location, template_element,
           /*self_closing=*/false,
           V8MutationRecordActiveTemplateStatus::Enum::kAbort,
           abort_invocation);
    return;
  }

  Attach(unadjusted_insertion_location, template_element);
}

void HTMLConstructionSite::InsertHTMLElement(AtomicHTMLToken* token) {
  Element* element = CreateElement(token, html_names::xhtmlNamespaceURI);
  HTMLStackItem* item = CreateStackItem(element, token);
  AttachOrFosterParent(item);
}

void HTMLConstructionSite::InsertSelfClosingHTMLElementDestroyingToken(
    AtomicHTMLToken* token) {
  DCHECK_EQ(token->GetType(), HTMLToken::kStartTag);
  // Normally HTMLElementStack is responsible for calling finishParsingChildren,
  // but self-closing elements are never in the element stack so the stack
  // doesn't get a chance to tell them that we're done parsing their children.
  Element* element = CreateElement(token, html_names::xhtmlNamespaceURI);
  AttachOrFosterParent(element, /*item=*/nullptr, /*self_closing=*/true);
  // FIXME: Do we want to acknowledge the token's self-closing flag?
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#acknowledge-self-closing-flag
}

void HTMLConstructionSite::InsertFormattingElement(AtomicHTMLToken* token) {
  // http://www.whatwg.org/specs/web-apps/current-work/multipage/parsing.html#the-stack-of-open-elements
  // Possible active formatting elements include:
  // a, b, big, code, em, font, i, nobr, s, small, strike, strong, tt, and u.
  // Keep full token attributes on the stack item for Noah's Ark and adoption
  // agency reconstruction.
  Element* element = CreateElement(token, html_names::xhtmlNamespaceURI);
  HTMLStackItem* item = HTMLStackItem::Create(element, token);
  AttachOrFosterParent(item);

  // Disallow custom elements from being on the stack of active formatting
  // elements.  https://github.com/whatwg/html/issues/12327 suggests changing
  // the spec to match this behavior.
  if (token->HasIsAttribute() &&
      RuntimeEnabledFeatures::CustomElementsDisableFormattingFixupsEnabled()) {
    return;
  }

  active_formatting_elements_.Append(item);
}

void HTMLConstructionSite::InsertScriptElement(AtomicHTMLToken* token) {
  CreateElementFlags flags;
  bool should_be_parser_inserted =
      parser_content_policy_ !=
      kAllowScriptingContentAndDoNotMarkAlreadyStarted;
  flags
      // http://www.whatwg.org/specs/web-apps/current-work/multipage/scripting-1.html#already-started
      // http://html5.org/specs/dom-parsing.html#dom-range-createcontextualfragment
      // For createContextualFragment, the specifications say to mark it
      // parser-inserted and already-started and later unmark them. However, we
      // short circuit that logic to avoid the subtree traversal to find script
      // elements since scripts can never see those flags or effects thereof.
      .SetCreatedByParser(should_be_parser_inserted,
                          should_be_parser_inserted ? document_ : nullptr)
      .SetAlreadyStarted(ShouldMarkScriptAlreadyStarted());
  HTMLScriptElement* element = nullptr;
  const auto* is_attribute = token->GetIsAttributeItem();
  bool sanitizer_allows_is_attribute =
      !sanitizer_ || sanitizer_->AllowIsAttribute(html_names::kScriptTag);
  if (is_attribute && sanitizer_allows_is_attribute) {
    element = To<HTMLScriptElement>(OwnerDocumentForCurrentNode().CreateElement(
        html_names::kScriptTag, flags, is_attribute->Value(),
        CustomElementRegistry::DefaultRegistry(OwnerDocumentForCurrentNode())));
  } else {
    element = MakeGarbageCollected<HTMLScriptElement>(
        OwnerDocumentForCurrentNode(), flags);
  }
  SetAttributes(element, token);
  HTMLStackItem* item = CreateStackItem(element, token);
  if (is_scripting_content_allowed_) {
    AttachOrFosterParent(item);
  } else {
    open_elements_.Push(item);
  }
}

void HTMLConstructionSite::InsertForeignElement(
    AtomicHTMLToken* token,
    const AtomicString& namespace_uri) {
  DCHECK_EQ(token->GetType(), HTMLToken::kStartTag);
  // parseError when xmlns or xmlns:xlink are wrong.
  DVLOG(1) << "Not implemented.";

  Element* element = CreateElement(token, namespace_uri);
  HTMLStackItem* item = nullptr;
  if (!token->SelfClosing()) {
    // Retain token attributes so HTMLElementStack::IsHTMLIntegrationPoint()
    // can inspect `encoding` on MathML `<annotation-xml>`.
    const bool should_copy_stack_attributes =
        namespace_uri == mathml_names::kNamespaceURI &&
        token->GetName() == mathml_names::kAnnotationXmlTag.LocalName();
    item = should_copy_stack_attributes
               ? HTMLStackItem::Create(element, token, namespace_uri)
               : CreateStackItem(element, token, namespace_uri);
  }
  if (is_scripting_content_allowed_ || !element->IsScriptElement()) {
    AttachOrFosterParent(element, item, token->SelfClosing());
  } else if (item) {
    open_elements_.Push(item);
  }
}

void HTMLConstructionSite::InsertTextNode(const StringView& string,
                                          WhitespaceMode whitespace_mode) {
  InsertionLocation location;
  location.parent = CurrentNode();

  if (ShouldFosterParent()) {
    FindFosterSite(location);
  }

  location = AdjustInsertionLocation(location);
  if (!location.IsValid()) {
    return;
  }
  if (auto* template_element =
          DynamicTo<HTMLTemplateElement>(*location.parent)) {
    // If the Document was detached in the middle of parsing, the template
    // element won't be able to initialize its contents.
    auto* patch = template_element->GetPatch();
    if (patch && !patch->IsExternal()) {
      patch->Apply(location);
    } else {
      location.parent = template_element->InsertionTarget();
      location.next_child = nullptr;
    }
    // If the Document was detached in the middle of parsing, the template
    // element won't be able to initialize its contents, so bail out.
    if (!location.parent) {
      return;
    }
  }

  // Unclear when parent != case occurs. Somehow we insert text into two
  // separate nodes while processing the same Token. The nextChild !=
  // dummy.nextChild case occurs whenever foster parenting happened and we hit a
  // new text node "<table>a</table>b" In either case we have to flush the
  // pending text into the task queue before making more.
  if (!pending_text_.IsEmpty() &&
      (pending_text_.parent != location.parent ||
       pending_text_.next_child != location.next_child)) {
    FlushPendingText();
  }
  if (RuntimeEnabledFeatures::HTMLParserReleasePendingTextEnabled()) {
    if (!string.empty()) {
      pending_text_.AppendFast(location.parent, location.next_child, string,
                               whitespace_mode);
    }
  } else {
    pending_text_.Append(location.parent, location.next_child, string,
                         whitespace_mode);
  }
}

void HTMLConstructionSite::Reparent(HTMLStackItem* new_parent,
                                    HTMLStackItem* child) {
  Node* child_node = child->GetNode();
  ContainerNode* parent_node = new_parent->GetNode();
  if (RemoveChildIfValidForRemoval(parent_node, child_node)) {
    return;
  }
  InsertionLocation location = AdjustInsertionLocation({parent_node, nullptr});
  if (!location.IsValid() ||
      RemoveChildIfValidForRemoval(location.parent, child_node)) {
    return;
  }
  if (!ShouldInsertChild(location, child_node)) {
    return;
  }
  Insert(location, child_node);
}

void HTMLConstructionSite::InsertAlreadyParsedChild(HTMLStackItem* new_parent,
                                                    HTMLStackItem* child) {
  if (new_parent->CausesFosterParenting()) {
    FosterParentAlreadyParsedChild(child->GetNode());
    return;
  }

  Node* child_node = child->GetNode();
  ContainerNode* parent_node = new_parent->GetNode();
  if (RemoveChildIfValidForRemoval(parent_node, child_node)) {
    return;
  }
  InsertionLocation location = AdjustInsertionLocation({parent_node, nullptr});
  if (!ShouldInsertChild(location, child_node)) {
    return;
  }
  Insert(location, child_node);
}

void HTMLConstructionSite::TakeAllChildren(HTMLStackItem* new_parent,
                                           HTMLStackItem* old_parent) {
  InsertionLocation location =
      AdjustInsertionLocation({new_parent->GetNode(), nullptr});
  if (!location.IsValid()) {
    return;
  }
  ActiveTemplateMutationScope template_scope(
      V8MutationRecordActiveTemplateStatus::Enum::kUpdate,
      CurrentActiveTemplateInvocation());
  location.parent->ParserTakeAllChildrenFrom(
      *To<ContainerNode>(old_parent->GetNode()));
}

void HTMLConstructionSite::RemoveNode(HTMLStackItem* child) {
  if (Node* node = child->GetNode()) {
    if (node->parentNode()) {
      ActiveTemplateMutationScope template_scope(
          V8MutationRecordActiveTemplateStatus::Enum::kUpdate,
          CurrentActiveTemplateInvocation());
      node->parentNode()->ParserRemoveChild(*node);
    }
  }
}

CreateElementFlags HTMLConstructionSite::GetCreateElementFlags() const {
  return is_parsing_fragment_ ? CreateElementFlags::ByFragmentParser(document_)
                              : CreateElementFlags::ByParser(document_);
}

bool HTMLConstructionSite::ShouldMarkScriptAlreadyStarted() const {
  if (parser_content_policy_ ==
          kAllowScriptingContentAndDoNotMarkAlreadyStarted ||
      parser_content_policy_ == kAllowScriptingContentAndMarkAsParserInserted) {
    return false;
  }
  if (is_parsing_fragment_) {
    return true;
  }
  // Scripts parsed into a document without a browsing context (e.g. DOMParser,
  // Document.parseHTMLUnsafe, createHTMLDocument + document.write, XHR) can
  // never execute during parsing. Mark them "already started" at creation so
  // unclosed <script> or implicitly-closed <svg><script> elements cannot
  // execute later when cloned or imported into an active document.
  return RuntimeEnabledFeatures::
             HTMLFramelessDocumentScriptAlreadyStartedEnabled() &&
         !document_->GetFrame();
}

Document& HTMLConstructionSite::OwnerDocumentForCurrentNode() {
  // TODO(crbug.com/1070667): For <template> elements, many operations need to
  // be re-targeted to the .content() document of the template. This function is
  // used in those places. The spec needs to be updated to reflect this
  // behavior, and when that happens, a link to the spec should be placed here.
  InsertionLocation location = CurrentInsertionLocation();
  if (ShouldFosterParent()) {
    FindFosterSite(location);
  }
  location = AdjustInsertionLocation(location);
  if (!location.IsValid()) {
    return document_->EnsureTemplateDocument();
  }
  ContainerNode* parent = location.parent;
  while (auto* template_element = DynamicTo<HTMLTemplateElement>(parent)) {
    if (auto* patch = template_element->GetPatch()) {
      if (!patch->IsExternal()) {
        parent = patch->parent();
        continue;
      }
    }
    // If the Document was detached in the middle of parsing, The template
    // element won't be able to initialize its contents. Fallback to the
    // current node's document in that case.
    if (auto* insertion_target = template_element->InsertionTarget()) {
      return insertion_target->GetDocument();
    }
    return template_element->GetDocument();
  }
  return parent->GetDocument();
}

// "look up a custom element definition" for a token
// https://html.spec.whatwg.org/C/#look-up-a-custom-element-definition
// static
CustomElementDefinition* HTMLConstructionSite::LookUpCustomElementDefinition(
    Document& document,
    const QualifiedName& tag_name,
    const AtomicString& is,
    CustomElementRegistry* registry) {
  // "2. If namespace is not the HTML namespace, return null."
  if (tag_name.NamespaceURI() != html_names::xhtmlNamespaceURI) {
    return nullptr;
  }

  if (!registry) {
    return nullptr;
  }

  const AtomicString& local_name = tag_name.LocalName();
  const AtomicString& name = !is.IsNull() ? is : local_name;
  CustomElementDescriptor descriptor(name, local_name);

  // 4.-6.
  return registry->DefinitionFor(descriptor);
}

// "create an element for a token"
// https://html.spec.whatwg.org/C/#create-an-element-for-the-token
Element* HTMLConstructionSite::CreateElement(
    AtomicHTMLToken* token,
    const AtomicString& namespace_uri,
    bool* has_custom_element_definition) {
  // "3. Let document be intended parent's node document."
  Document& document = OwnerDocumentForCurrentNode();

  // "4. Let local name be the tag name of the token."
  const bool is_known_html_tag =
      token->IsValidHTMLTag() && namespace_uri == html_names::xhtmlNamespaceURI;
  QualifiedName tag_name =
      is_known_html_tag
          ? static_cast<const QualifiedName&>(
                html_names::TagToQualifiedName(token->GetHTMLTag()))
          : QualifiedName(g_null_atom, token->GetName(), namespace_uri);
  // "5. Let is be the value of the "is" attribute in the given token ..." etc.
  const Attribute* is_attribute = token->GetIsAttributeItem();
  // If sanitizer_ is set and if santizer_ would not allow the "is" attribute,
  // then we will just pretend to not have seen it.
  Document& creation_document =
      (sanitizer_ && !sanitizer_->IsElementAllowed(tag_name))
          ? document.EnsureTemplateDocument()
          : document;
  bool sanitizer_allows_is_attribute =
      !sanitizer_ || sanitizer_->AllowIsAttribute(tag_name);
  const AtomicString& is = (is_attribute && sanitizer_allows_is_attribute)
                               ? is_attribute->Value()
                               : g_null_atom;
  // "6. Let registry be the result of looking up a custom element registry
  // given intended parent."
  CustomElementRegistry* registry = custom_element_registry_;
  // Look up intended parent's custom element registry. Note that if the
  // intended parent is a template element, which means it will create a
  // document fragment, the custom element registry should be null.
  ContainerNode* intended_parent = CurrentNode();
  if (sanitizer_) {
    for (HTMLStackItem* parent_item = CurrentStackItem();
         IsUnwrappedBySanitizer(sanitizer_.Get(), parent_item);
         parent_item = parent_item->NextItemInStack()) {
      if (parent_item->IsReplacedWithChildren()) {
        intended_parent = parent_item->ReplacedInsertionParent();
        break;
      }
      intended_parent = parent_item->NextItemInStack()->GetNode();
    }
  }
  if (intended_parent == open_elements_.RootNode() && root_insertion_point_) {
    intended_parent = root_insertion_point_->target.Get();
  }
  if (document.IsTemplateDocument()) {
    // Template content documents have no browsing context, so no registry
    // can exist. This covers deeper descendants inside template content as
    // well as elements created after an insertion location becomes invalid.
    registry = nullptr;
  } else if (intended_parent != open_elements_.RootNode()) {
    if (auto* tmpl = DynamicTo<HTMLTemplateElement>(intended_parent)) {
      if (Patch* patch = tmpl->GetPatch(); patch && !patch->IsExternal()) {
        // Patched elements are inserted into the patch target, not the
        // template's content, so resolve the registry from the patch target.
        intended_parent = patch->parent();
      } else if (tmpl->IsShadowRootModeTemplate()) {
        // For declarative shadow root templates, the insertion target is the
        // shadow root itself. Use the shadow root's registry so elements get
        // the correct tree scope registry (null for scoped-waiting, global
        // for non-scoped).
        registry =
            To<ShadowRoot>(tmpl->InsertionTarget())->customElementRegistry();
        intended_parent = nullptr;
      } else {
        // Regular <template> element: content goes into a template content
        // document which has no browsing context, so no registry can exist.
        registry = nullptr;
        intended_parent = nullptr;
      }
    }
    if (intended_parent && intended_parent != open_elements_.RootNode() &&
        (is_parsing_fragment_ || document.ScopedCustomElementRegistryUsed() ||
         &document != document_)) {
      // Only perform the per-element registry lookup when it may differ from
      // the cached custom_element_registry_: during fragment parsing, when
      // scoped registries are in use, or when a script has moved the current
      // node to a different document mid-parse (stale cached registry).
      if (auto* element = DynamicTo<Element>(intended_parent)) {
        registry = element->customElementRegistry();
      } else if (auto* shadow = DynamicTo<ShadowRoot>(intended_parent)) {
        registry = shadow->customElementRegistry();
      }
    }
  }
  // If the token has the "customelementregistry" content attribute, override
  // the registry to null. This allows declarative opt-out from the default
  // registry during parsing.
  if (registry && token->HasCustomElementRegistryAttribute()) {
    document.SetScopedCustomElementRegistryUsed();
    registry = nullptr;
  }
  // 8. Let definition be the result of looking up a custom element definition
  // given registry, given namespace, local name and is.
  // Built-in HTML tags never contain a hyphen, so without an `is` attribute
  // they can never match a custom element definition.
  CustomElementDefinition* definition = nullptr;
  const bool is_builtin_uncustomized_html =
      is_known_html_tag && is.IsNull() &&
      RuntimeEnabledFeatures::HTMLParserBuiltinElementFastPathEnabled();
  if (!is_builtin_uncustomized_html &&
      (!sanitizer_ || sanitizer_->IsElementAllowed(tag_name))) {
    definition =
        LookUpCustomElementDefinition(document, tag_name, is, registry);
  }
  if (has_custom_element_definition) {
    *has_custom_element_definition = definition != nullptr;
  }
  // "5. If definition is non-null and the parser was not originally created
  // for the HTML fragment parsing algorithm, then let will execute script
  // be true."
  bool will_execute_script = definition && !is_parsing_fragment_;

  Element* element;

  // This check and the steps inside are duplicated in
  // XMLDocumentParser::StartElementNs.
  if (will_execute_script) {
    // "6.1 Increment the document's throw-on-dynamic-insertion counter."
    ThrowOnDynamicMarkupInsertionCountIncrementer
        throw_on_dynamic_markup_insertions(&document);
    std::optional<ThrowOnDynamicMarkupInsertionCountIncrementer>
        throw_on_parser_dynamic_markup_insertions;
    if (document_ != &document &&
        RuntimeEnabledFeatures::
            HTMLParserThrowOnDynamicMarkupInsertionInParserDocumentEnabled()) {
      throw_on_parser_dynamic_markup_insertions.emplace(document_.Get());
    }

    // "6.2 If the JavaScript execution context stack is empty,
    // then perform a microtask checkpoint."

    // TODO(dominicc): This is the way the Blink HTML parser performs
    // checkpoints, but note the spec is different--it talks about the
    // JavaScript stack, not the script nesting level.
    if (0u == reentry_permit_->ScriptNestingLevel()) {
      document.GetAgent().event_loop()->PerformMicrotaskCheckpoint();
    }

    // "6.3 Push a new element queue onto the custom element
    // reactions stack."
    CEReactionsScope reactions(document.GetAgent().isolate());

    // "7. Let element be the result of creating an element given document,
    // localName, given namespace, null, and is. If will execute script is true,
    // set the synchronous custom elements flag; otherwise, leave it unset."
    // TODO(crbug.com/1080673): We clear the CreatedbyParser flag here, so that
    // elements get fully constructed. Some elements (e.g. HTMLInputElement)
    // only partially construct themselves when created by the parser, but since
    // this is a custom element, we need a fully-constructed element here.
    element = definition->CreateElement(
        creation_document, tag_name,
        GetCreateElementFlags().SetCreatedByParser(false, nullptr));

    // "8. Append each attribute in the given token to element." We don't use
    // setAttributes here because the custom element constructor may have
    // manipulated attributes.
    for (const auto& attribute : token->Attributes()) {
      element->setAttribute(attribute.GetName(), attribute.Value());
    }

    // "9. If will execute script is true, then ..." etc. The CEReactionsScope
    // and ThrowOnDynamicMarkupInsertionCountIncrementer destructors implement
    // steps 9.1-3.
  } else {
    if (definition) {
      DCHECK(GetCreateElementFlags().IsAsyncCustomElements());
      element = definition->CreateElement(creation_document, tag_name,
                                          GetCreateElementFlags());
    } else {
      // SVG <script> in foreign content is created here, not in
      // InsertScriptElement(). Mark them "already started" when required by the
      // parser (fragment parsing or frameless document parsing), so an inert
      // SVG script can't run when later cloned or imported.
      CreateElementFlags flags = GetCreateElementFlags();
      if (tag_name == svg_names::kScriptTag &&
          ShouldMarkScriptAlreadyStarted() &&
          (!is_parsing_fragment_ ||
           RuntimeEnabledFeatures::SvgScriptFragmentAlreadyStartedEnabled())) {
        flags.SetAlreadyStarted(true);
      }
      const auto registry_assignment =
          CustomElementRegistryAssignment::ResolveNullableRegistry(
              registry,
              CustomElementRegistryAssignment::NullRegistryFallback::kWait);
      if (is_builtin_uncustomized_html) {
        // Known built-in HTML tags without `is` never need SetIsValue() or
        // kUndefined custom-element state, so bypass CustomElement creation.
        element =
            creation_document.CreateRawHTMLElement(token->GetHTMLTag(), flags);
        element->SetCustomElementRegistry(registry_assignment);
      } else {
        element = CustomElement::CreateUncustomizedOrUndefinedElement(
            creation_document, tag_name, flags, is, registry_assignment);
      }
    }
    // Definition for the created element does not exist here and it cannot be
    // custom, precustomized, or failed.
    DCHECK_NE(element->GetCustomElementState(), CustomElementState::kCustom);
    DCHECK_NE(element->GetCustomElementState(),
              CustomElementState::kPreCustomized);
    DCHECK_NE(element->GetCustomElementState(), CustomElementState::kFailed);

    // TODO(dominicc): Move these steps so they happen for custom
    // elements as well as built-in elements when customized built in
    // elements are implemented for resettable, listed elements.

    // 10. If element has an xmlns attribute in the XMLNS namespace
    // whose value is not exactly the same as the element's namespace,
    // that is a parse error. Similarly, if element has an xmlns:xlink
    // attribute in the XMLNS namespace whose value is not the XLink
    // Namespace, that is a parse error.

    // TODO(dominicc): Implement step 10 when the HTML parser does
    // something useful with parse errors.

    // 11. If element is a resettable element, invoke its reset
    // algorithm. (This initializes the element's value and
    // checkedness based on the element's attributes.)
    // TODO(dominicc): Implement step 11, resettable elements.

    // 12. If element is a form-associated element, and the form
    // element pointer is not null, and there is no template element
    // on the stack of open elements, ...
    if (form_ && document.GetFrame()) {
      auto* html_element = DynamicTo<HTMLElement>(element);
      FormAssociated* form_associated_element =
          html_element ? html_element->ToFormAssociatedOrNull() : nullptr;
      if (form_associated_element) {
        // ... and element is either not listed or doesn't have a form
        // attribute, and the intended parent is in the same tree as the
        // element pointed to by the form element pointer, associate
        // element with the form element pointed to by the form element
        // pointer, and suppress the running of the reset the form owner
        // algorithm when the parser subsequently attempts to insert the
        // element.

        // TODO(dominicc): There are many differences to the spec here;
        // some of them are observable:
        //
        // - The HTML spec tracks whether there is a template element on
        //   the stack both for manipulating the form element pointer
        //   and using it here.
        // - FormAssociated::AssociateWith implementations don't do the
        //   "same tree" check; for example
        //   HTMLImageElement::AssociateWith just checks whether the form
        //   is in *a* tree. This check should be done here consistently.
        // - ListedElement is a mixin; add IsListedElement and skip
        //   setting the form for listed attributes with form=. Instead
        //   we set attributes (step 8) out of order, after this step,
        //   to reset the form association.
        form_associated_element->AssociateWith(form_);
      }
    }
    // "8. Append each attribute in the given token to element."
    SetAttributes(element, token);
  }

  return element;
}

HTMLStackItem* HTMLConstructionSite::CreateElementFromSavedToken(
    HTMLStackItem* item) {
  Element* element;
  // NOTE: Moving from item -> token -> item copies the Attribute vector twice!
  AtomicHTMLToken fake_token(HTMLToken::kStartTag, item->GetTokenName(),
                             item->TakeAttributes());
  element = CreateElement(&fake_token, item->NamespaceURI());
  return HTMLStackItem::Create(element, &fake_token, item->NamespaceURI());
}

bool HTMLConstructionSite::IndexOfFirstUnopenFormattingElement(
    unsigned& first_unopen_element_index) const {
  if (active_formatting_elements_.IsEmpty()) {
    return false;
  }
  unsigned index = active_formatting_elements_.size();
  do {
    --index;
    const HTMLFormattingElementList::Entry& entry =
        active_formatting_elements_.at(index);
    if (entry.IsMarker() || open_elements_.Contains(entry.GetElement())) {
      first_unopen_element_index = index + 1;
      return first_unopen_element_index < active_formatting_elements_.size();
    }
  } while (index);
  first_unopen_element_index = index;
  return true;
}

void HTMLConstructionSite::ReconstructTheActiveFormattingElements() {
  unsigned first_unopen_element_index;
  while (IndexOfFirstUnopenFormattingElement(first_unopen_element_index)) {
    HTMLStackItem* unopened_item =
        active_formatting_elements_.at(first_unopen_element_index).StackItem();
    HTMLStackItem* reconstructed = CreateElementFromSavedToken(unopened_item);
    // AttachOrFosterParent() can execute script synchronously (e.g. via blur
    // handlers on foster parenting), which might re-enter the parser and
    // reallocate active_formatting_elements_. Avoid holding references to an
    // HTMLFormattingElementList::Entry across the call and re-find the entry
    // afterwards.
    AttachOrFosterParent(reconstructed);
    if (first_unopen_element_index < active_formatting_elements_.size() &&
        active_formatting_elements_.at(first_unopen_element_index)
                .StackItem() == unopened_item) {
      active_formatting_elements_.at(first_unopen_element_index)
          .ReplaceElement(reconstructed);
    } else if (HTMLFormattingElementList::Entry* entry =
                   active_formatting_elements_.Find(
                       unopened_item->GetElement())) {
      entry->ReplaceElement(reconstructed);
    }
  }
}

void HTMLConstructionSite::GenerateImpliedEndTagsWithExclusion(
    const HTMLTokenName& name) {
  while (HasImpliedEndTag(CurrentStackItem()) &&
         !CurrentStackItem()->MatchesHTMLTag(name)) {
    open_elements_.Pop();
  }
}

void HTMLConstructionSite::GenerateImpliedEndTags() {
  while (HasImpliedEndTag(CurrentStackItem())) {
    open_elements_.Pop();
  }
}

bool HTMLConstructionSite::InQuirksMode() {
  return in_quirks_mode_;
}

// Adjusts |location| to match the "adjusted insertion location" determined by
// the foster parenting algorithm, laid out as the substeps of step 2 of
// https://html.spec.whatwg.org/C/#appropriate-place-for-inserting-a-node
void HTMLConstructionSite::FindFosterSite(InsertionLocation& location) {
  // 2.1
  HTMLStackItem* last_template =
      open_elements_.Topmost(html_names::HTMLTag::kTemplate);

  // 2.2
  HTMLStackItem* last_table =
      open_elements_.Topmost(html_names::HTMLTag::kTable);

  // 2.3
  if (last_template &&
      (!last_table || last_template->IsAboveItemInStack(last_table))) {
    location.parent = last_template->GetElement();
    return;
  }

  // 2.4
  if (!last_table) {
    // Fragment case
    location.parent = open_elements_.RootNode();  // DocumentFragment
    return;
  }

  // 2.5
  if (last_table->IsReplacedWithChildren()) {
    location.parent = last_table->ReplacedInsertionParent();
    location.next_child = last_table->ReplacedInsertionNextChild();
    return;
  }
  if (ContainerNode* parent = last_table->GetElement()->parentNode()) {
    location.parent = parent;
    if (!IsA<HTMLTemplateElement>(parent)) {
      location.next_child = last_table->GetElement();
    }
    return;
  }

  // 2.6, 2.7
  location.parent = last_table->NextItemInStack()->GetNode();
}

bool HTMLConstructionSite::ShouldFosterParent() const {
  return redirect_attach_to_foster_parent_ &&
         CurrentStackItem()->IsElementNode() &&
         CurrentStackItem()->CausesFosterParenting();
}

void HTMLConstructionSite::FosterParent(Node* node) {
  InsertionLocation location;
  FindFosterSite(location);
  DCHECK(location.parent);
  InsertionLocation adjusted_location = AdjustInsertionLocation(location);
  if (!ShouldInsertChild(adjusted_location, node)) {
    if (auto* element = DynamicTo<Element>(node)) {
      if (HTMLStackItem* item = open_elements_.Find(element);
          item && CheckSanitizerAction(element) ==
                      Sanitizer::Action::kReplaceWithChildren) {
        item->SetReplacedInsertionLocation(adjusted_location.parent,
                                           adjusted_location.next_child);
      }
    }
    return;
  }
  FlushPendingText();
  auto* element_child = DynamicTo<Element>(node);
  if (RuntimeEnabledFeatures::HTMLParserTrackOpenElementsEnabled()) {
    // See the comment in Attach() for why this precedes Insert().
    if (element_child) {
      element_child->BeginParsingChildren();
    }
    Insert(adjusted_location, node);
  } else {
    Insert(adjusted_location, node);
    if (element_child) {
      element_child->BeginParsingChildren();
    }
  }
}

void HTMLConstructionSite::FosterParentAlreadyParsedChild(Node* child) {
  InsertionLocation location;
  FindFosterSite(location);
  DCHECK(location.parent);
  if (RemoveChildIfValidForRemoval(location.parent, child)) {
    return;
  }
  InsertionLocation adjusted_location = AdjustInsertionLocation(location);
  if (!adjusted_location.IsValid() ||
      RemoveChildIfValidForRemoval(adjusted_location.parent, child)) {
    return;
  }
  if (!ShouldInsertChild(adjusted_location, child)) {
    return;
  }
  FlushPendingText();
  Insert(adjusted_location, child);
}

void HTMLConstructionSite::FosterParentReplacedElement(HTMLStackItem* item) {
  InsertionLocation location;
  FindFosterSite(location);
  CHECK(location.parent);
  InsertionLocation adjusted_location = AdjustInsertionLocation(location);
  item->SetReplacedInsertionLocation(adjusted_location.parent,
                                     adjusted_location.next_child);
}

void HTMLConstructionSite::PendingText::Trace(Visitor* visitor) const {
  visitor->Trace(parent);
  visitor->Trace(next_child);
}

}  // namespace blink
