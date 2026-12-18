/*
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009 Apple Inc. All rights
 * reserved.
 * Copyright (C) 2008, 2009, 2010, 2011 Google Inc. All rights reserved.
 * Copyright (C) 2011 Igalia S.L.
 * Copyright (C) 2011 Motorola Mobility. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/editing/serializers/serialization.h"

#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/elapsed_timer.h"
#include "base/unguessable_token.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/single_request_url_loader_factory.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/css/counters_attachment_context.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/cdata_section.h"
#include "third_party/blink/renderer/core/dom/child_list_mutation_scope.h"
#include "third_party/blink/renderer/core/dom/comment.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/document_init.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/editing/editing_strategy.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/iterators/text_iterator.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/serializers/markup_accumulator.h"
#include "third_party/blink/renderer/core/editing/serializers/styled_markup_serializer.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/editing/visible_units.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_base_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_br_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_link_element.h"
#include "third_party/blink/renderer/core/html/html_meta_element.h"
#include "third_party/blink/renderer/core/html/html_quote_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html/html_table_cell_element.h"
#include "third_party/blink/renderer/core/html/html_table_element.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser_fastpath.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/mathml/mathml_element.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer_api.h"
#include "third_party/blink/renderer/core/svg/svg_style_element.h"
#include "third_party/blink/renderer/core/svg/svg_use_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_names.h"
#include "third_party/blink/renderer/platform/bindings/exception_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/runtime_call_stats.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/line_ending.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

class AttributeChange {
  DISALLOW_NEW();

 public:
  AttributeChange() : name_(QualifiedName::Null()) {}

  AttributeChange(Element* element,
                  const QualifiedName& name,
                  const String& value)
      : element_(element), name_(name), value_(value) {}

  void Apply() { element_->setAttribute(name_, AtomicString(value_)); }

  void Trace(Visitor* visitor) const { visitor->Trace(element_); }

 private:
  Member<Element> element_;
  QualifiedName name_;
  String value_;
};

}  // namespace blink

WTF_ALLOW_INIT_WITH_MEM_FUNCTIONS(blink::AttributeChange)

namespace blink {

namespace {

class EmptyLocalFrameClientWithFailingLoaderFactory final
    : public EmptyLocalFrameClient {
 public:
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory()
      override {
    return base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
        BindOnce(
            [](const network::ResourceRequest& resource_request,
               mojo::PendingReceiver<network::mojom::URLLoader> receiver,
               mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
              mojo::Remote<network::mojom::URLLoaderClient> remote(
                  std::move(client));
              remote->OnComplete(
                  network::URLLoaderCompletionStatus(net::ERR_FAILED));
            }));
  }
};

void CompleteUrls(DocumentFragment& fragment, const String& base_url) {
  HeapVector<AttributeChange> changes;

  KURL parsed_base_url(base_url);

  if (parsed_base_url.ProtocolIsJavaScript()) {
    return;
  }

  for (Element& element : ElementTraversal::DescendantsOf(fragment)) {
    AttributeCollection attributes = element.Attributes();
    // AttributeCollection::iterator end = attributes.end();
    for (const auto& attribute : attributes) {
      if (element.IsURLAttribute(attribute) && !attribute.Value().empty()) {
        // Defense-in-depth: never resolve a URL attribute into a
        // "javascript:" URL. Not reachable from current callers, since the
        // parser strips such attributes when scripting content is disallowed.
        KURL completed_url(parsed_base_url, attribute.Value());
        // Keep the raw spelling so reparsing retains dangling-markup detection.
        if (completed_url.ProtocolIsJavaScript() ||
            completed_url.PotentiallyDanglingMarkup()) {
          continue;
        }
        changes.push_back(AttributeChange(&element, attribute.GetName(),
                                          completed_url.GetString()));
      }
    }
  }

  for (auto& change : changes)
    change.Apply();
}

bool IsHtmlBlockElement(const Node* node) {
  DCHECK(node);
  return IsA<HTMLTableCellElement>(*node) ||
         IsNonTableCellHtmlBlockElement(node);
}

// Helper function to check if a node is a MathML math element
bool IsMathmlMathElement(const Node* node) {
  const auto* element = DynamicTo<MathMLElement>(node);
  if (!element) {
    return false;
  }
  return element->HasTagName(mathml_names::kMathTag);
}

HTMLElement* AncestorToRetainStructureAndAppearanceForBlock(
    Element* common_ancestor_block) {
  if (!common_ancestor_block)
    return nullptr;

  if (common_ancestor_block->HasTagName(html_names::kTbodyTag) ||
      IsA<HTMLTableRowElement>(*common_ancestor_block))
    return Traversal<HTMLTableElement>::FirstAncestor(*common_ancestor_block);

  if (IsNonTableCellHtmlBlockElement(common_ancestor_block)) {
    return To<HTMLElement>(common_ancestor_block);
  }

  return nullptr;
}

inline HTMLElement* AncestorToRetainStructureAndAppearance(
    Node* common_ancestor) {
  return AncestorToRetainStructureAndAppearanceForBlock(
      EnclosingBlock(common_ancestor));
}

inline HTMLElement* AncestorToRetainStructureAndAppearanceWithNoLayoutObject(
    const Node& common_ancestor) {
  auto* common_ancestor_block = To<HTMLElement>(EnclosingNodeOfType(
      FirstPositionInOrBeforeNode(common_ancestor), IsHtmlBlockElement));
  return AncestorToRetainStructureAndAppearanceForBlock(common_ancestor_block);
}

template <typename Strategy>
Element* HighestAncestorToWrapMarkup(
    const PositionTemplate<Strategy>& start_position,
    const PositionTemplate<Strategy>& end_position,
    const CreateMarkupOptions& options) {
  Node* first_node = start_position.NodeAsRangeFirstNode();
  // For compatibility reason, we use container node of start and end
  // positions rather than first node and last node in selection.
  Node* common_ancestor =
      Strategy::CommonAncestor(*start_position.ComputeContainerNode(),
                               *end_position.ComputeContainerNode());
  DCHECK(common_ancestor);
  Element* special_common_ancestor = nullptr;
  if (options.ShouldAnnotateForInterchange()) {
    // Include ancestors that aren't completely inside the range but are
    // required to retain the structure and appearance of the copied markup.
    special_common_ancestor =
        AncestorToRetainStructureAndAppearance(common_ancestor);
    if (first_node) {
      const Position& first_node_position =
          FirstPositionInOrBeforeNode(*first_node);
      if (Node* parent_list_node =
              EnclosingNodeOfType(first_node_position, IsListItem)) {
        if (AreSameRanges(parent_list_node, start_position, end_position)) {
          ContainerNode* ancestor = parent_list_node->parentNode();
          while (ancestor && !IsHtmlListElement(ancestor)) {
            ancestor = ancestor->parentNode();
          }
          special_common_ancestor = To<Element>(ancestor);
        }
      }

      // Retain the Mail quote level by including all ancestor mail block
      // quotes.
      if (auto* highest_mail_blockquote =
              To<HTMLQuoteElement>(HighestEnclosingNodeOfType(
                  first_node_position, IsMailHtmlBlockquoteElement,
                  kCanCrossEditingBoundary))) {
        special_common_ancestor = highest_mail_blockquote;
      }

      // Retain MathML structure by including ancestor <math> elements.
      // This ensures that when copying MathML content, the semantic context
      // is preserved even for partial selections within math expressions.
      if (auto* highest_math_element =
              To<MathMLElement>(HighestEnclosingNodeOfType(
                  first_node_position, IsMathmlMathElement,
                  kCanCrossEditingBoundary))) {
        special_common_ancestor = highest_math_element;
      }
    }
  }

  Node* check_ancestor =
      special_common_ancestor ? special_common_ancestor : common_ancestor;
  if (check_ancestor->GetLayoutObject()) {
    // We want to constrain the ancestor to the enclosing block.
    // Ex: <b><p></p></b> is an ill-formed html and we don't want to return <b>
    // as the ancestor because paragraph element is the enclosing block of the
    // start and end positions provided to this API.
    // TODO(editing-dev): Make |HighestEnclosingNodeOfType| take const pointer
    // to remove the |const_cast| below.
    Node* constraining_ancestor =
        options.ConstrainingAncestor()
            ? const_cast<Node*>(options.ConstrainingAncestor())
            : EnclosingBlock(check_ancestor);
    auto* new_special_common_ancestor = To<Element>(HighestEnclosingNodeOfType(
        Position::FirstPositionInNode(*check_ancestor),
        &IsPresentationalHtmlElement, kCanCrossEditingBoundary,
        constraining_ancestor));
    if (new_special_common_ancestor) {
      special_common_ancestor = new_special_common_ancestor;
    }
  }

  // If a single tab is selected, commonAncestor will be a text node inside a
  // tab span. If two or more tabs are selected, commonAncestor will be the tab
  // span. In either case, if there is a specialCommonAncestor already, it will
  // necessarily be above any tab span that needs to be included.
  if (!special_common_ancestor && IsTabSpanElementTextNode(common_ancestor)) {
    special_common_ancestor = To<Element>(Strategy::Parent(*common_ancestor));
  }
  if (!special_common_ancestor && IsTabSpanElement(common_ancestor)) {
    special_common_ancestor = To<Element>(common_ancestor);
  }

  if (auto* enclosing_anchor = To<Element>(EnclosingElementWithTag(
          Position::FirstPositionInNode(special_common_ancestor
                                            ? *special_common_ancestor
                                            : *common_ancestor),
          html_names::kATag))) {
    special_common_ancestor = enclosing_anchor;
  }

  return special_common_ancestor;
}

bool IsForeignElementForSerialization(const Element& element) {
  if (!IsA<HTMLElement>(element)) {
    return true;
  }
  const AtomicString& local_name = element.localName();
  return EqualIgnoringAsciiCase(local_name,
                                mathml_names::kMathTag.LocalName()) ||
         EqualIgnoringAsciiCase(local_name, svg_names::kSVGTag.LocalName());
}

}  // namespace

bool IsInForeignContentForSerialization(const Node& node) {
  // Check both DOM tree (`NodeTraversal`) and flat tree (`FlatTreeTraversal`)
  // ancestors because serialization can run with either `EditingStrategy` or
  // `EditingInFlatTreeStrategy` (and `StyledMarkupAccumulator` is not templated
  // on `Strategy`):
  // - A light-DOM node slotted into a `<slot>` inside a shadow-DOM `<math>` has
  //   `<math>` as an ancestor only in `FlatTreeTraversal`, not `NodeTraversal`.
  // - Conversely, `<slot>` elements or unslotted children inside `<math>`
  //   serialized via `EditingStrategy` have `<math>` as an ancestor only in
  //   `NodeTraversal`, not `FlatTreeTraversal`.
  for (const Node& runner : NodeTraversal::InclusiveAncestorsOf(node)) {
    if (const auto* element = DynamicTo<Element>(runner)) {
      if (IsForeignElementForSerialization(*element)) {
        return true;
      }
    }
  }
  if (!node.IsShadowRoot()) {
    for (const Node& runner : FlatTreeTraversal::InclusiveAncestorsOf(node)) {
      if (const auto* element = DynamicTo<Element>(runner)) {
        if (IsForeignElementForSerialization(*element)) {
          return true;
        }
      }
    }
  }
  return false;
}

bool PropertyMissingOrEqualToNone(CSSPropertyValueSet* style,
                                  CSSPropertyID property_id) {
  if (!style) {
    return false;
  }
  const CSSValue* value = style->GetPropertyCSSValue(property_id);
  if (!value) {
    return true;
  }
  auto* identifier_value = DynamicTo<CSSIdentifierValue>(value);
  if (!identifier_value) {
    return false;
  }
  return identifier_value->GetValueID() == CSSValueID::kNone;
}

template <typename Strategy>
class CreateMarkupAlgorithm {
 public:
  static String CreateMarkup(
      const PositionTemplate<Strategy>& start_position,
      const PositionTemplate<Strategy>& end_position,
      const CreateMarkupOptions& options = CreateMarkupOptions());
};

// FIXME: Shouldn't we omit style info when annotate ==
// DoNotAnnotateForInterchange?
// FIXME: At least, annotation and style info should probably not be included in
// range.markupString()
template <typename Strategy>
String CreateMarkupAlgorithm<Strategy>::CreateMarkup(
    const PositionTemplate<Strategy>& start_position,
    const PositionTemplate<Strategy>& end_position,
    const CreateMarkupOptions& options) {
  if (start_position.IsNull() || end_position.IsNull())
    return g_empty_string;

  CHECK_LE(start_position.CompareTo(end_position), 0);

  bool collapsed = start_position == end_position;
  if (collapsed)
    return g_empty_string;
  Node* common_ancestor =
      Strategy::CommonAncestor(*start_position.ComputeContainerNode(),
                               *end_position.ComputeContainerNode());
  if (!common_ancestor)
    return g_empty_string;

  Document* document = start_position.GetDocument();

  DCHECK(!document->NeedsLayoutTreeUpdate());
  DocumentLifecycle::DisallowTransitionScope disallow_transition(
      document->Lifecycle());

  Element* special_common_ancestor = HighestAncestorToWrapMarkup<Strategy>(
      start_position, end_position, options);
  StyledMarkupSerializer<Strategy> serializer(start_position, end_position,
                                              special_common_ancestor, options);
  return serializer.CreateMarkup();
}

String CreateMarkup(const Position& start_position,
                    const Position& end_position,
                    const CreateMarkupOptions& options) {
  return CreateMarkupAlgorithm<EditingStrategy>::CreateMarkup(
      start_position, end_position, options);
}

String CreateMarkup(const PositionInFlatTree& start_position,
                    const PositionInFlatTree& end_position,
                    const CreateMarkupOptions& options) {
  return CreateMarkupAlgorithm<EditingInFlatTreeStrategy>::CreateMarkup(
      start_position, end_position, options);
}

DocumentFragment* CreateFragmentFromMarkup(
    Document& document,
    const String& markup,
    const String& base_url,
    ParserContentPolicy parser_content_policy) {
  // We use a fake body element here to trick the HTML parser to using the
  // InBody insertion mode.
  auto* fake_body = MakeGarbageCollected<HTMLBodyElement>(document);
  DocumentFragment* fragment = DocumentFragment::Create(document);

  fragment->ParseHTML(markup, fake_body, /*registry*/ nullptr,
                      parser_content_policy);

  if (!base_url.empty() && base_url != BlankUrl() &&
      base_url != document.BaseURL()) {
    CompleteUrls(*fragment, base_url);
  }

  return fragment;
}

static const char kFragmentMarkerTag[] = "webkit-fragment-marker";

static bool FindNodesSurroundingContext(DocumentFragment* fragment,
                                        Comment*& node_before_context,
                                        Comment*& node_after_context) {
  if (!fragment->firstChild())
    return false;
  for (Node& node : NodeTraversal::StartsAt(*fragment->firstChild())) {
    auto* comment_node = DynamicTo<Comment>(node);
    if (comment_node && comment_node->data() == kFragmentMarkerTag) {
      if (!node_before_context) {
        node_before_context = comment_node;
      } else {
        node_after_context = comment_node;
        return true;
      }
    }
  }
  return false;
}

static void TrimFragment(DocumentFragment* fragment,
                         Comment* node_before_context,
                         Comment* node_after_context) {
  Node* next = nullptr;
  for (Node* node = fragment->firstChild(); node; node = next) {
    if (node_before_context->IsDescendantOf(node)) {
      next = NodeTraversal::Next(*node);
      continue;
    }
    next = NodeTraversal::NextSkippingChildren(*node);
    DCHECK(!node->contains(node_after_context))
        << node << " " << node_after_context;
    node->parentNode()->RemoveChild(node, ASSERT_NO_EXCEPTION);
    if (node_before_context == node)
      break;
  }

  DCHECK(node_after_context->parentNode()) << node_after_context;
  for (Node* node = node_after_context; node; node = next) {
    next = NodeTraversal::NextSkippingChildren(*node);
    node->parentNode()->RemoveChild(node, ASSERT_NO_EXCEPTION);
  }
}

DocumentFragment* CreateFragmentFromMarkupWithContext(
    Document& document,
    const String& markup,
    wtf_size_t fragment_start,
    wtf_size_t fragment_end,
    const String& base_url,
    ParserContentPolicy parser_content_policy) {
  // FIXME: Need to handle the case where the markup already contains these
  // markers.

  StringBuilder tagged_markup;
  tagged_markup.Append(markup.subview(0, fragment_start));
  MarkupFormatter::AppendComment(kFragmentMarkerTag, tagged_markup);
  tagged_markup.Append(markup.DeprecatedSubstring(
      fragment_start, fragment_end - fragment_start));
  MarkupFormatter::AppendComment(kFragmentMarkerTag, tagged_markup);
  tagged_markup.Append(markup.DeprecatedSubstring(fragment_end));

  DocumentFragment* tagged_fragment = CreateFragmentFromMarkup(
      document, tagged_markup.ReleaseString(), base_url, parser_content_policy);

  Comment* node_before_context = nullptr;
  Comment* node_after_context = nullptr;
  if (!FindNodesSurroundingContext(tagged_fragment, node_before_context,
                                   node_after_context))
    return nullptr;

  auto* tagged_document = MakeGarbageCollected<Document>(
      DocumentInit::Create()
          .WithExecutionContext(document.GetExecutionContext())
          .WithAgent(document.GetAgent()));

  auto* root =
      MakeGarbageCollected<Element>(QualifiedName::Null(), tagged_document);
  root->AppendChild(tagged_fragment);
  tagged_document->AppendChild(root);

  const EphemeralRange range(
      Position::AfterNode(*node_before_context).ParentAnchoredEquivalent(),
      Position::BeforeNode(*node_after_context).ParentAnchoredEquivalent());

  DCHECK(range.CommonAncestorContainer());
  Node& common_ancestor = *range.CommonAncestorContainer();
  HTMLElement* special_common_ancestor =
      AncestorToRetainStructureAndAppearanceWithNoLayoutObject(common_ancestor);

  // When there's a special common ancestor outside of the fragment, we must
  // include it as well to preserve the structure and appearance of the
  // fragment. For example, if the fragment contains TD, we need to include the
  // enclosing TABLE tag as well.
  DocumentFragment* fragment = DocumentFragment::Create(document);
  if (special_common_ancestor)
    fragment->AppendChild(special_common_ancestor);
  else
    fragment->ParserTakeAllChildrenFrom(To<ContainerNode>(common_ancestor));

  TrimFragment(fragment, node_before_context, node_after_context);

  return fragment;
}

String CreateMarkup(const Node* node,
                    ChildrenOnly children_only,
                    ResolveUrls should_resolve_urls,
                    const ShadowRootInclusion& shadow_root_inclusion) {
  if (!node)
    return "";

  MarkupAccumulator accumulator(should_resolve_urls,
                                IsA<HTMLDocument>(node->GetDocument())
                                    ? SerializationType::kHtml
                                    : SerializationType::kXml,
                                shadow_root_inclusion);
  return accumulator.SerializeNodes<EditingStrategy>(*node, children_only);
}

static void FillContainerFromString(ContainerNode* paragraph,
                                    const StringView& string) {
  Document& document = paragraph->GetDocument();

  if (string.empty()) {
    paragraph->AppendChild(MakeGarbageCollected<HTMLBRElement>(document));
    return;
  }

  DCHECK(!string.contains('\n')) << string;

  Vector<StringView> tab_list = string.Split('\t');
  StringBuilder tab_text;
  bool first = true;
  wtf_size_t num_entries = tab_list.size();
  for (wtf_size_t i = 0; i < num_entries; ++i) {
    const StringView& s = tab_list[i];

    // append the non-tab textual part
    if (!s.empty()) {
      if (!tab_text.empty()) {
        paragraph->AppendChild(
            CreateTabSpanElement(document, tab_text.ToString()));
        tab_text.Clear();
      }
      Text* text_node = document.createTextNode(
          StringWithRebalancedWhitespace(s, first, i + 1 == num_entries));
      paragraph->AppendChild(text_node);
    }

    // there is a tab after every entry, except the last entry
    // (if the last character is a tab, the list gets an extra empty entry)
    if (i + 1 != num_entries) {
      tab_text.Append('\t');
    } else if (!tab_text.empty()) {
      paragraph->AppendChild(
          CreateTabSpanElement(document, tab_text.ReleaseString()));
    }
    first = false;
  }
}

bool IsPlainTextMarkup(Node* node) {
  DCHECK(node);
  auto* element = DynamicTo<HTMLDivElement>(*node);
  if (!element)
    return false;

  if (!element->hasAttributes())
    return false;

  if (element->HasOneChild()) {
    return element->firstChild()->IsTextNode() ||
           element->firstChild()->hasChildren();
  }

  return element->HasChildCount(2) &&
         IsTabSpanElementTextNode(element->firstChild()->firstChild()) &&
         element->lastChild()->IsTextNode();
}

static bool ShouldPreserveNewline(const EphemeralRange& range) {
  if (Node* node = range.StartPosition().NodeAsRangeFirstNode()) {
    if (LayoutObject* layout_object = node->GetLayoutObject())
      return layout_object->Style().ShouldPreserveBreaks();
  }

  if (Node* node = range.StartPosition().AnchorNode()) {
    if (LayoutObject* layout_object = node->GetLayoutObject())
      return layout_object->Style().ShouldPreserveBreaks();
  }

  return false;
}

DocumentFragment* CreateFragmentFromText(const EphemeralRange& context,
                                         const String& text) {
  if (context.IsNull())
    return nullptr;

  Document& document = context.GetDocument();
  DocumentFragment* fragment = document.createDocumentFragment();

  if (text.empty())
    return fragment;

  String string = NormalizeLineEndingsToLf(text);

  if (!IsRichlyEditablePosition(context.StartPosition()) ||
      ShouldPreserveNewline(context)) {
    fragment->AppendChild(document.createTextNode(string));
    if (string.ends_with('\n')) {
      auto* element = MakeGarbageCollected<HTMLBRElement>(document);
      element->setAttribute(html_names::kClassAttr,
                            AtomicString(AppleInterchangeNewline));
      fragment->AppendChild(element);
    }
    return fragment;
  }

  // A string with no newlines gets added inline, rather than being put into a
  // paragraph.
  if (!string.contains('\n')) {
    FillContainerFromString(fragment, string);
    return fragment;
  }

  // Break string into paragraphs. Extra line breaks turn into empty paragraphs.
  Element* block =
      EnclosingBlock(context.StartPosition().NodeAsRangeFirstNode());
  // Cloning a table cell per line nests invalid markup inside the cell
  // (https://crbug.com/41170588); use default paragraph elements instead.
  bool use_clones_of_enclosing_block =
      block && !IsA<HTMLBodyElement>(block) && !IsA<HTMLHtmlElement>(block) &&
      block != RootEditableElementOf(context.StartPosition()) &&
      !(RuntimeEnabledFeatures::
            PasteMultilineTextIntoTableCellAsBlocksEnabled() &&
        IsA<HTMLTableCellElement>(block));

  // `list` will contain empty strings.
  Vector<StringView> list = StringView(string).Split('\n');
  wtf_size_t num_lines = list.size();
  for (wtf_size_t i = 0; i < num_lines; ++i) {
    const StringView& s = list[i];

    Element* element = nullptr;
    if (s.empty() && i + 1 == num_lines) {
      // For last line, use the "magic BR" rather than a P.
      element = MakeGarbageCollected<HTMLBRElement>(document);
      element->setAttribute(html_names::kClassAttr,
                            AtomicString(AppleInterchangeNewline));
    } else {
      if (use_clones_of_enclosing_block)
        element = &block->CloneWithoutChildren();
      else
        element = CreateDefaultParagraphElement(document);
      FillContainerFromString(element, s);
    }
    fragment->AppendChild(element);
  }
  return fragment;
}

DocumentFragment* CreateFragmentForTransformToFragment(
    const String& source_string,
    const String& source_mime_type,
    Document& output_doc) {
  DocumentFragment* fragment = output_doc.createDocumentFragment();

  // The HTML spec says that we should execute scripts and set their already
  // started flag to false for transformToFragment, so we use
  // kAllowScriptingContentAndDoNotMarkAlreadyStarted in ParseHTML and ParseXML
  // below. https://html.spec.whatwg.org/multipage/scripting.html#scriptTagXSLT

  if (source_mime_type == "text/html") {
    // As far as I can tell, there isn't a spec for how transformToFragment is
    // supposed to work. Based on the documentation I can find, it looks like we
    // want to start parsing the fragment in the InBody insertion mode.
    // Unfortunately, that's an implementation detail of the parser. We achieve
    // that effect here by passing in a fake body element as context for the
    // fragment.
    auto* fake_body = MakeGarbageCollected<HTMLBodyElement>(output_doc);
    fragment->ParseHTML(source_string, fake_body, /*registry*/ nullptr,
                        kAllowScriptingContentAndDoNotMarkAlreadyStarted);
  } else if (source_mime_type == "text/plain") {
    fragment->ParserAppendChild(Text::Create(output_doc, source_string));
  } else {
    bool successful_parse =
        fragment->ParseXML(source_string, nullptr, IGNORE_EXCEPTION,
                           kAllowScriptingContentAndDoNotMarkAlreadyStarted);
    if (!successful_parse)
      return nullptr;
  }

  // FIXME: Do we need to mess with URLs here?

  return fragment;
}

void ReplaceChildrenWithFragment(ContainerNode* container,
                                 DocumentFragment* fragment,
                                 ExceptionState& exception_state) {
  DCHECK(container);
  RUNTIME_CALL_TIMER_SCOPE(
      container->GetDocument().GetAgent().isolate(),
      RuntimeCallStats::CounterId::kReplaceChildrenWithFragment);
  ContainerNode* container_node(container);

  if (RuntimeEnabledFeatures::ReplaceChildrenWithFragmentFastPathEnabled() &&
      !fragment->firstChild() && !container_node->hasChildren()) {
    return;
  }

  ChildListMutationScope mutation(*container_node);

  if (!fragment->firstChild()) {
    container_node->RemoveChildren();
    return;
  }

  // FIXME: No need to replace the child it is a text node and its contents are
  // already == text.
  if (container_node->HasOneChild()) {
    container_node->ReplaceChild(fragment, container_node->firstChild(),
                                 exception_state);
    return;
  }

  if (!RuntimeEnabledFeatures::ReplaceChildrenWithFragmentFastPathEnabled() ||
      container_node->hasChildren()) {
    container_node->RemoveChildren();
  }
  container_node->AppendChild(fragment, exception_state);
}

void ReplaceChildrenWithText(ContainerNode* container,
                             const String& text,
                             ExceptionState& exception_state) {
  DCHECK(container);
  ContainerNode* container_node(container);

  ChildListMutationScope mutation(*container_node);

  // NOTE: This method currently always creates a text node, even if that text
  // node will be empty.
  Text* text_node = Text::Create(container_node->GetDocument(), text);

  // FIXME: No need to replace the child it is a text node and its contents are
  // already == text.
  if (container_node->HasOneChild()) {
    container_node->ReplaceChild(text_node, container_node->firstChild(),
                                 exception_state);
    return;
  }

  container_node->RemoveChildren();
  container_node->AppendChild(text_node, exception_state);
}

void MergeWithNextTextNode(Text* text_node, ExceptionState& exception_state) {
  DCHECK(text_node);
  auto* text_next = DynamicTo<Text>(text_node->nextSibling());
  if (!text_next)
    return;

  text_node->appendData(text_next->data());
  if (text_next->parentNode()) {
    // Might have been removed by synchronous event.
    text_next->remove(exception_state);
  }
}

static Document* CreateStagingDocumentForMarkupSanitization(
    AgentGroupScheduler& agent_group_scheduler) {
  Page* page = Page::CreateNonOrdinary(GetStaticEmptyChromeClientInstance(),
                                       agent_group_scheduler,
                                       /*color_provider_colors=*/nullptr);

  page->GetSettings().SetScriptEnabled(false);
  page->GetSettings().SetPluginsEnabled(false);
  page->GetSettings().SetParserScriptingFlagPolicy(
      ParserScriptingFlagPolicy::kEnabled);

  auto* client =
      MakeGarbageCollected<EmptyLocalFrameClientWithFailingLoaderFactory>();
  LocalFrame* frame = MakeGarbageCollected<LocalFrame>(
      client, *page,
      nullptr,  // FrameOwner*
      nullptr,  // Frame* parent
      nullptr,  // Frame* previous_sibling
      FrameInsertType::kInsertInConstructor, blink::LocalFrameToken(),
      nullptr,            // WindowAgentFactory*
      nullptr,            // InterfaceRegistry*
      mojo::NullRemote()  // BrowserInterfaceBroker
  );
  // Don't leak the actual viewport size to unsanitized markup
  LocalFrameView* frame_view =
      MakeGarbageCollected<LocalFrameView>(*frame, gfx::Size(800, 600));
  frame->SetView(frame_view);
  // TODO(https://crbug.com/1355751) Initialize `storage_key`.
  frame->Init(/*opener=*/nullptr, DocumentToken(),
              /*devtools_navigation_token=*/base::UnguessableToken::Create(),
              /*initiator_state_token=*/InitiatorStateToken(),
              /*policy_container=*/nullptr, StorageKey(),
              /*document_ukm_source_id=*/ukm::kInvalidSourceId,
              /*creator_base_url=*/NullUrl());

  Document* document = frame->GetDocument();
  DCHECK(document);
  DCHECK(IsA<HTMLDocument>(document));
  DCHECK(document->body());

  document->SetIsForMarkupSanitization(true);

  return document;
}

static bool ContainsStyleElements(const DocumentFragment& fragment) {
  for (const Node& node : NodeTraversal::DescendantsOf(fragment)) {
    if (IsA<HTMLStyleElement>(node) || IsA<SVGStyleElement>(node))
      return true;
  }
  return false;
}

// Remove <base>, <link>, and <meta>, which can change URL resolution, load
// resources, or navigate when inserted into a document. Do not rely on
// unrendered-element filtering: author CSS can make these elements rendered.
static void StripBaseLinkAndMetaElements(DocumentFragment& fragment) {
  HeapVector<Member<DocumentFragment>> fragments;
  fragments.push_back(&fragment);
  while (!fragments.empty()) {
    DocumentFragment* current_fragment = fragments.back();
    fragments.pop_back();
    Node* next = nullptr;
    for (Node* node = current_fragment->firstChild(); node; node = next) {
      if (IsA<HTMLBaseElement>(*node) || IsA<HTMLLinkElement>(*node) ||
          IsA<HTMLMetaElement>(*node)) {
        next = NodeTraversal::NextSkippingChildren(*node, current_fragment);
        node->remove();
      } else {
        // Template contents are separate fragments, not ordinary DOM children.
        if (auto* template_element = DynamicTo<HTMLTemplateElement>(*node)) {
          if (DocumentFragment* content = template_element->getContent()) {
            fragments.push_back(content);
          }
        }
        next = NodeTraversal::Next(*node, current_fragment);
      }
    }
  }
}

// Returns true if any svg <use> element is removed.
static bool StripSvgUseNonLocalHrefs(Node& node) {
  if (auto* use = DynamicTo<SVGUseElement>(node)) {
    SVGURLReferenceResolver resolver(use->HrefString(), use->GetDocument());
    if (!resolver.IsLocal() || resolver.AbsoluteUrl().ProtocolIsData()) {
      node.remove();
      return true;
    }
  }
  bool stripped = false;
  for (Node* child = node.firstChild(); child;) {
    Node* next = child->nextSibling();
    if (StripSvgUseNonLocalHrefs(*child)) {
      stripped = true;
    }
    child = next;
  }
  return stripped;
}

namespace {

constexpr wtf_size_t kMaxSanitizationIterations = 16;

}  // namespace

String CreateStrictlyProcessedMarkupWithContext(
    Document& document,
    const String& raw_markup,
    wtf_size_t fragment_start,
    wtf_size_t fragment_end,
    const String& base_url,
    ChildrenOnly children_only,
    ResolveUrls should_resolve_urls,
    const ShadowRootInclusion& shadow_root_inclusion) {
  if (raw_markup.empty())
    return String();

  Document* staging_document = CreateStagingDocumentForMarkupSanitization(
      *document.GetFrame()->GetFrameScheduler()->GetAgentGroupScheduler());

  // Iterate on parsing, sanitization and serialization until the markup is
  // stable, or if we have exceeded the maximum allowed number of iterations.
  String last_markup;
  String markup = raw_markup;
  for (wtf_size_t iteration = 0;
       iteration < kMaxSanitizationIterations && last_markup != markup;
       ++iteration) {
    last_markup = markup;

    DocumentFragment* fragment = CreateFragmentFromMarkupWithContext(
        *staging_document, last_markup, fragment_start, fragment_end, NullUrl(),
        kDisallowScriptingAndPluginContent);
    if (!fragment) {
      staging_document->GetPage()->WillBeDestroyed();
      return String();
    }

    StripBaseLinkAndMetaElements(*fragment);

    bool needs_sanitization = false;
    if (ContainsStyleElements(*fragment))
      needs_sanitization = true;
    if (StripSvgUseNonLocalHrefs(*fragment)) {
      needs_sanitization = true;
    }

    if (!needs_sanitization) {
      markup = CreateMarkup(fragment);
    } else {
      Element* body = staging_document->body();
      staging_document->body()->appendChild(fragment);
      staging_document->UpdateStyleAndLayout(DocumentUpdateReason::kEditing);

      // This sanitizes stylesheets in the markup into element inline styles
      markup = CreateMarkup(Position::FirstPositionInNode(*body),
                            Position::LastPositionInNode(*body),
                            CreateMarkupOptions::Builder()
                                .SetShouldAnnotateForInterchange(true)
                                .SetIsForMarkupSanitization(true)
                                .Build());

      body->RemoveChildren();
    }

    fragment_start = 0;
    fragment_end = markup.length();
  }

  String final_markup;
  // Sanitization succeeds only if the markup can stabilize.
  if (last_markup == markup) {
    DocumentFragment* final_fragment =
        CreateFragmentFromMarkup(*staging_document, markup, base_url,
                                 kDisallowScriptingAndPluginContent);
    final_markup = CreateMarkup(final_fragment, children_only,
                                should_resolve_urls, shadow_root_inclusion);
  }
  staging_document->GetPage()->WillBeDestroyed();
  return final_markup;
}

String ComputePlainTextForRenderingHolder(const Element& holder) {
  const EphemeralRange range =
      CreateVisibleSelection(
          SelectionInDomTree::Builder().SelectAllChildren(holder).Build())
          .ToNormalizedEphemeralRange();
  const TextIteratorBehavior behavior = TextIteratorBehavior::Builder()
                                            .SetEmitsOriginalText(true)
                                            .SetIgnoresStyleVisibility(true)
                                            .Build();
  return PlainText(range, behavior);
}

String ComputePlainTextForRenderingInIsolatedDocument(
    Document& document,
    const DocumentFragment& fragment,
    const Element& root_editable_element) {
  if (!document.GetFrame()) {
    return fragment.textContent(/*convert_brs_to_newlines=*/true);
  }
  Document* staging_document = CreateStagingDocumentForMarkupSanitization(
      *document.GetFrame()->GetFrameScheduler()->GetAgentGroupScheduler());
  auto* holder = MakeGarbageCollected<HTMLDivElement>(*staging_document);
  if (const ComputedStyle* style = root_editable_element.GetComputedStyle()) {
    for (CSSPropertyID property_id :
         {CSSPropertyID::kWebkitUserModify, CSSPropertyID::kWhiteSpaceCollapse,
          CSSPropertyID::kTextWrapMode}) {
      if (const CSSValue* value =
              CSSProperty::Get(property_id)
                  .CSSValueFromComputedStyle(*style, /*layout_object=*/nullptr,
                                             /*allow_visited_style=*/false,
                                             CSSValuePhase::kComputedValue)) {
        holder->SetInlineStyleProperty(property_id, *value);
      }
    }
  }
  if (Node* imported =
          staging_document->importNode(const_cast<DocumentFragment*>(&fragment),
                                       /*deep=*/true, IGNORE_EXCEPTION)) {
    holder->AppendChild(imported);
  }
  staging_document->body()->AppendChild(holder);
  staging_document->UpdateStyleAndLayout(DocumentUpdateReason::kEditing);

  String text = ComputePlainTextForRenderingHolder(*holder);
  staging_document->GetPage()->WillBeDestroyed();
  return text;
}

DocumentFragment* CreateStrictlyProcessedFragmentFromMarkupWithContext(
    Document& document,
    const String& raw_markup,
    wtf_size_t fragment_start,
    wtf_size_t fragment_end,
    const String& base_url) {
  String sanitized_markup = CreateStrictlyProcessedMarkupWithContext(
      document, raw_markup, fragment_start, fragment_end, NullUrl());
  if (sanitized_markup.IsNull())
    return nullptr;
  return CreateFragmentFromMarkup(document, sanitized_markup, base_url,
                                  kDisallowScriptingAndPluginContent);
}

template class CORE_TEMPLATE_EXPORT CreateMarkupAlgorithm<EditingStrategy>;
template class CORE_TEMPLATE_EXPORT
    CreateMarkupAlgorithm<EditingInFlatTreeStrategy>;

}  // namespace blink
