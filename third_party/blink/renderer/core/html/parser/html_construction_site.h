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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_CONSTRUCTION_SITE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_CONSTRUCTION_SITE_H_

#include <optional>

#include "base/check_op.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_mutation_record_active_template_status.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/html/parser/html_element_stack.h"
#include "third_party/blink/renderer/core/html/parser/html_formatting_element_list.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

// Tracks whitespace properties of accumulated pending text. Joining two
// whitespace segments (including two kNewlineThenWhitespace segments) yields
// kAllWhitespace rather than kNewlineThenWhitespace.
enum class WhitespaceMode {
  kWhitespaceUnknown,
  kNotAllWhitespace,
  kAllWhitespace,
  // Even stronger guarantee: string of type '\n[space]*'.
  kNewlineThenWhitespace,
};

class ActiveTemplateInvocation;
class AtomicHTMLToken;
class CustomElementDefinition;
class Document;
class Element;
class HTMLFormElement;
class HTMLParserReentryPermit;
class ParserRootInsertionPoint;
class PatchMarkerMap;
class ProcessingInstruction;
class StreamingSanitizer;

class HTMLConstructionSite final {
  DISALLOW_NEW();

 public:
  struct InsertionLocation {
    STACK_ALLOCATED();

   public:
    bool IsValid() const {
      return parent && (!next_child || next_child->parentNode() == parent);
    }

    ContainerNode* parent = nullptr;
    Node* next_child = nullptr;
  };

  static constexpr unsigned kMaximumHTMLParserDOMTreeDepth = 512;

  HTMLConstructionSite(HTMLParserReentryPermit*,
                       Document&,
                       ParserContentPolicy,
                       ContainerNode*,
                       Element*,
                       CustomElementRegistry*,
                       StreamingSanitizer*,
                       ParserRootInsertionPoint*);
  HTMLConstructionSite(const HTMLConstructionSite&) = delete;
  HTMLConstructionSite& operator=(const HTMLConstructionSite&) = delete;
  ~HTMLConstructionSite();

  void Trace(Visitor*) const;

  void Detach();

  void FlushPendingText();

  bool HasPendingTasks() const { return !pending_text_.IsEmpty(); }

  void SetDefaultCompatibilityMode();
  void ProcessEndOfFile();
  void FinishedParsing();

  void InsertDoctype(AtomicHTMLToken*);
  void InsertProcessingInstruction(AtomicHTMLToken*);
  void InsertProcessingInstructionOnDocument(AtomicHTMLToken*);
  void InsertProcessingInstructionOnHTMLHtmlElement(AtomicHTMLToken*);
  void InsertComment(AtomicHTMLToken*);
  void InsertCommentOnDocument(AtomicHTMLToken*);
  void InsertCommentOnHTMLHtmlElement(AtomicHTMLToken*);
  void InsertHTMLElement(AtomicHTMLToken*);
  void InsertHTMLTemplateElement(AtomicHTMLToken*, String);
  void InsertSelfClosingHTMLElementDestroyingToken(AtomicHTMLToken*);
  void InsertFormattingElement(AtomicHTMLToken*);
  void InsertHTMLHeadElement(AtomicHTMLToken*);
  void InsertHTMLBodyElement(AtomicHTMLToken*);
  void InsertHTMLFormElement(AtomicHTMLToken*,
                             bool is_demoted,
                             bool is_parsing_template_contents);
  void InsertScriptElement(AtomicHTMLToken*);
  void InsertTextNode(const StringView&,
                      WhitespaceMode = WhitespaceMode::kWhitespaceUnknown);
  void InsertForeignElement(AtomicHTMLToken*,
                            const AtomicString& namespace_uri);

  void InsertHTMLHtmlStartTagBeforeHTML(AtomicHTMLToken*);
  void InsertHTMLHtmlStartTagInBody(AtomicHTMLToken*);
  void InsertHTMLBodyStartTagInBody(AtomicHTMLToken*);

  void Reparent(HTMLStackItem* new_parent, HTMLStackItem* child);
  void RemoveNode(HTMLStackItem* child);

  Sanitizer::Action CheckSanitizerAction(Node* node) const;
  Sanitizer::Action SanitizeAndReturnAction(Node* node) const;

  // insertAlreadyParsedChild assumes that |child| has already been parsed
  // (i.e., we're just moving it around in the tree rather than parsing it for
  // the first time). That means this function doesn't call beginParsingChildren
  // / finishParsingChildren.
  void InsertAlreadyParsedChild(HTMLStackItem* new_parent,
                                HTMLStackItem* child);
  void TakeAllChildren(HTMLStackItem* new_parent, HTMLStackItem* old_parent);

  HTMLStackItem* CreateElementFromSavedToken(HTMLStackItem*);

  bool ShouldFosterParent() const;
  void FosterParent(Node*);
  void FosterParentAlreadyParsedChild(Node*);
  void FosterParentReplacedElement(HTMLStackItem*);

  bool IndexOfFirstUnopenFormattingElement(
      unsigned& first_unopen_element_index) const;
  void ReconstructTheActiveFormattingElements();

  void GenerateImpliedEndTags();
  void GenerateImpliedEndTagsWithExclusion(const HTMLTokenName& name);

  bool InQuirksMode();

  bool IsEmpty() const { return !open_elements_.StackDepth(); }
  Element* CurrentElement() const { return open_elements_.Top(); }
  ContainerNode* CurrentNode() const { return open_elements_.TopNode(); }
  HTMLStackItem* CurrentStackItem() const {
    return open_elements_.TopStackItem();
  }
  Document& OwnerDocumentForCurrentNode();
  HTMLElementStack* OpenElements() const { return &open_elements_; }
  HTMLFormattingElementList* ActiveFormattingElements() const {
    return &active_formatting_elements_;
  }
  bool CurrentIsRootNode() {
    return open_elements_.TopNode() == open_elements_.RootNode();
  }

  Element* Head() const { return head_->GetElement(); }
  HTMLStackItem* HeadStackItem() const { return head_.Get(); }

  bool IsFormElementPointerNonNull() const { return form_ != nullptr; }
  HTMLFormElement* TakeForm();

  ParserContentPolicy GetParserContentPolicy() {
    return parser_content_policy_;
  }

  static CustomElementDefinition* LookUpCustomElementDefinition(
      Document&,
      const QualifiedName&,
      const AtomicString& is,
      CustomElementRegistry* registry);

  class [[nodiscard]] RedirectToFosterParentGuard {
    STACK_ALLOCATED();

   public:
    RedirectToFosterParentGuard(HTMLConstructionSite& tree)
        : tree_(tree),
          was_redirecting_before_(tree.redirect_attach_to_foster_parent_) {
      tree_.redirect_attach_to_foster_parent_ = true;
    }

    RedirectToFosterParentGuard(const RedirectToFosterParentGuard&) = delete;
    RedirectToFosterParentGuard& operator=(const RedirectToFosterParentGuard&) =
        delete;

    ~RedirectToFosterParentGuard() {
      tree_.redirect_attach_to_foster_parent_ = was_redirecting_before_;
    }

   private:
    HTMLConstructionSite& tree_;
    bool was_redirecting_before_;
  };

 private:
  void SetCompatibilityMode(Document::CompatibilityMode);
  void SetCompatibilityModeFromDoctype(const html_names::HTMLTag tag,
                                       const String& public_id,
                                       const String& system_id);

  void Insert(InsertionLocation location,
              Node* child,
              std::optional<V8MutationRecordActiveTemplateStatus::Enum>
                  active_template_status = std::nullopt,
              ActiveTemplateInvocation* active_template_invocation = nullptr);
  void Attach(InsertionLocation location,
              Node* child,
              bool self_closing = false,
              std::optional<V8MutationRecordActiveTemplateStatus::Enum>
                  active_template_status = std::nullopt,
              ActiveTemplateInvocation* active_template_invocation = nullptr);
  void Attach(ContainerNode* parent, Node* child, bool self_closing = false) {
    Attach({parent, nullptr}, child, self_closing);
  }
  void AttachProcessingInstruction(InsertionLocation location,
                                   ProcessingInstruction* pi);
  // Returns std::nullopt when fragment marker tracking does not apply (caller
  // falls back to TreeScope or DOM traversal), or the (possibly null) map when
  // this fragment parse tracks all markers.
  std::optional<const PatchMarkerMap*> FragmentPatchMarkersForLookup() const;

  void AttachOrFosterParent(Node* child,
                            HTMLStackItem* item = nullptr,
                            bool self_closing = false);
  void AttachOrFosterParent(HTMLStackItem* item);

  InsertionLocation CurrentInsertionLocation();
  InsertionLocation AdjustInsertionLocation(InsertionLocation location);

  void FindFosterSite(InsertionLocation&);

  CreateElementFlags GetCreateElementFlags() const;
  bool ShouldMarkScriptAlreadyStarted() const;
  Element* CreateElement(AtomicHTMLToken*,
                         const AtomicString& namespace_uri,
                         bool* has_custom_element_definition = nullptr);

  void MergeAttributesFromTokenIntoElement(AtomicHTMLToken*, Element*);

  bool ShouldInsertChild(const InsertionLocation& location, Node* child);
  ActiveTemplateInvocation* CurrentActiveTemplateInvocation(
      Node* node_being_inserted = nullptr) const;
  void SetAttributes(Element* element, AtomicHTMLToken* token);

  Member<HTMLParserReentryPermit> reentry_permit_;
  Member<Document> document_;

  // This is the root ContainerNode to which the parser attaches all newly
  // constructed nodes. It points to a DocumentFragment when parsing fragments
  // and a Document in all other cases.
  Member<ContainerNode> attachment_root_;

  Member<Element> context_element_;

  Member<ParserRootInsertionPoint> root_insertion_point_;

  // https://html.spec.whatwg.org/C/#head-element-pointer
  Member<HTMLStackItem> head_;
  // https://html.spec.whatwg.org/C/#form-element-pointer
  Member<HTMLFormElement> form_;
  mutable HTMLElementStack open_elements_;
  mutable HTMLFormattingElementList active_formatting_elements_;

  class PendingText final {
    DISALLOW_NEW();

   public:
    PendingText() : whitespace_mode(WhitespaceMode::kWhitespaceUnknown) {}

    // Appends `new_string` and updates `whitespace_mode` (no-op if empty).
    void Append(ContainerNode* new_parent,
                Node* new_next_child,
                const StringView& new_string,
                WhitespaceMode new_whitespace_mode);

    // Appends a non-empty `new_string`, eagerly classifying single-segment text
    // and fast-pathing short newline-and-whitespace segments via
    // NewlineThenWhitespaceStringsTable.
    void AppendFast(ContainerNode* new_parent,
                    Node* new_next_child,
                    const StringView& new_string,
                    WhitespaceMode new_whitespace_mode);

    // Resets all pending text fields unconditionally (unlike Discard()).
    void Clear();

    void Discard() {
      if (IsEmpty()) {
        return;
      }

      Clear();
    }

    bool IsEmpty() const {
      // When the stringbuilder is empty, the parent and whitespace should also
      // be "empty".
      DCHECK_EQ(string_builder.empty(), !parent);
      DCHECK(!string_builder.empty() || !next_child);
      DCHECK(!string_builder.empty() ||
             (whitespace_mode == WhitespaceMode::kWhitespaceUnknown));
      return string_builder.empty();
    }

    void Trace(Visitor*) const;

    Member<ContainerNode> parent;
    Member<Node> next_child;
    StringBuilder string_builder;
    WhitespaceMode whitespace_mode;
  };

  PendingText pending_text_;

  const ParserContentPolicy parser_content_policy_;
  const bool is_scripting_content_allowed_;
  bool is_parsing_fragment_;

  // http://www.whatwg.org/specs/web-apps/current-work/multipage/tokenization.html#parsing-main-intable
  // In the "in table" insertion mode, we sometimes get into a state where
  // "whenever a node would be inserted into the current node, it must instead
  // be foster parented."  This flag tracks whether we're in that state.
  bool redirect_attach_to_foster_parent_;

  bool in_quirks_mode_;

  // Whether duplicate attribute was reported.
  bool reported_duplicate_attribute_ = false;

  // The custom element registry used to parse html and grab definition from
  // when custom elements are encountered.
  Member<CustomElementRegistry> custom_element_registry_;

  Member<StreamingSanitizer> sanitizer_;
  Member<PatchMarkerMap> fragment_patch_markers_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_CONSTRUCTION_SITE_H_
