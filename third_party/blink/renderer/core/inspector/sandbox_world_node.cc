// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"

#include <cstdint>
#include <optional>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_document_ready_state.h"
#include "third_party/blink/renderer/core/dom/attr.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/dom/static_node_list.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_output_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/option_list.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_base_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_embed_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_link_element.h"
#include "third_party/blink/renderer/core/html/html_meta_element.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/html_source_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/track/html_track_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/mathml/mathml_element.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/ascii_ctype.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/gfx/geometry/rect_f.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

namespace blink {

namespace {

bool IsDatasetAttribute(const Attribute& attr) {
  if (!attr.NamespaceURI().IsNull()) {
    return false;
  }
  const AtomicString& local_name = attr.LocalName();
  // "data-" contains no ASCII uppercase characters, so checking the full name
  // matches the HTML dataset rule for the suffix after the prefix.
  return local_name.starts_with("data-") && local_name.ContainsNoAsciiUpper();
}

template <typename CharType>
String ConvertDataAttributeToDatasetKey(base::span<const CharType> chars) {
  static constexpr size_t kDataAttributePrefixLength = 5;
  StringBuilder builder;
  for (size_t i = kDataAttributePrefixLength; i < chars.size(); ++i) {
    CharType character = chars[i];
    if (character == '-' && i + 1 < chars.size() &&
        IsAsciiLower(chars[i + 1])) {
      builder.Append(ToAsciiUpper(chars[i + 1]));
      ++i;
    } else {
      builder.Append(character);
    }
  }
  return builder.ReleaseString();
}

String ConvertDataAttributeToDatasetKey(const StringView& attr_name) {
  return VisitCharacters(attr_name, [](auto chars) {
    return ConvertDataAttributeToDatasetKey(chars);
  });
}

TreeScope* AsTreeScope(Node* node) {
  if (auto* doc = DynamicTo<Document>(node)) {
    return doc;
  }
  if (auto* shadow_root = DynamicTo<ShadowRoot>(node)) {
    return shadow_root;
  }
  return nullptr;
}

v8::MaybeLocal<v8::Object> CreateFrozenRectObject(v8::Isolate* isolate,
                                                  v8::Local<v8::Context> ctx,
                                                  const gfx::RectF& rect) {
  v8::Context::Scope context_scope(ctx);
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  auto set_num = [&](const char* name, double val) -> bool {
    return obj
        ->CreateDataProperty(ctx, V8AtomicString(isolate, name),
                             v8::Number::New(isolate, val))
        .FromMaybe(false);
  };
  if (!set_num("x", rect.x()) || !set_num("y", rect.y()) ||
      !set_num("width", rect.width()) || !set_num("height", rect.height()) ||
      !set_num("top", rect.y()) || !set_num("right", rect.right()) ||
      !set_num("bottom", rect.bottom()) || !set_num("left", rect.x())) {
    return v8::MaybeLocal<v8::Object>();
  }
  if (!obj->SetIntegrityLevel(ctx, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Object>();
  }
  return obj;
}

bool IsNodeOrAncestorSensitive(const Node& node) {
  const Node* current = &node;
  if (const auto* attr = DynamicTo<Attr>(current)) {
    current = attr->ownerElement();
  }
  // Walk DOM, shadow-host, and assigned-slot ancestors. Node::AssignedSlot()
  // runs Pass 1 slot-assignment recalculation only (no script, events, DOM
  // mutation, or style/layout update), ensuring newly appended or re-slotted
  // light-DOM nodes do not escape redaction before the next lifecycle update.
  while (current) {
    if (const auto* element = DynamicTo<Element>(current);
        element && element->ShouldRedactSensitiveContent()) {
      return true;
    }
    if (HTMLSlotElement* slot = current->AssignedSlot()) {
      current = slot;
    } else {
      current = current->ParentOrShadowHostNode();
    }
  }
  return false;
}

}  // namespace

SandboxWorldNode::SandboxWorldNode(SandboxWorldContext* context, Node* node)
    : context_(context), node_(node) {
  DCHECK(context_);
  DCHECK(node_);
}

bool SandboxWorldNode::CheckWorldIsAlive(
    ExceptionState& exception_state) const {
  if (context_->IsAlive()) [[likely]] {
    return true;
  }
  exception_state.ThrowTypeError(SandboxWorldContext::kDestroyedWorldMessage);
  return false;
}

uint16_t SandboxWorldNode::nodeType(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return 0;
  }
  return node_->getNodeType();
}

String SandboxWorldNode::nodeName(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  return node_->nodeName();
}

String SandboxWorldNode::nodeValue(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsNodeOrAncestorSensitive(*node_)) {
    return String();
  }
  return node_->nodeValue();
}

String SandboxWorldNode::textContent(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsNodeOrAncestorSensitive(*node_)) {
    return String();
  }
  if (node_->IsDocumentNode() || !node_->IsContainerNode()) {
    return node_->textContent();
  }
  StringBuilder content;
  const Node* node = NodeTraversal::FirstChild(*node_);
  while (node) {
    if (const auto* element = DynamicTo<Element>(node)) {
      HTMLSlotElement* slot = element->AssignedSlot();
      if (element->ShouldRedactSensitiveContent() ||
          (slot && IsNodeOrAncestorSensitive(*slot))) {
        node = NodeTraversal::NextSkippingChildren(*node, node_.Get());
        continue;
      }
    }
    if (const auto* text_node = DynamicTo<Text>(node)) {
      HTMLSlotElement* slot = text_node->AssignedSlot();
      if (!slot || !IsNodeOrAncestorSensitive(*slot)) {
        content.Append(text_node->data());
      }
    }
    node = NodeTraversal::Next(*node, node_.Get());
  }
  return content.ReleaseString();
}

String SandboxWorldNode::innerText(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* html_element = DynamicTo<HTMLElement>(node_.Get());
  if (!html_element) {
    return String();
  }
  // Update style and layout before checking sensitivity so
  // `-webkit-text-security` latching and assigned-slot data are up to date.
  html_element->GetDocument().UpdateStyleAndLayoutForNode(
      html_element, DocumentUpdateReason::kInspector);
  if (IsNodeOrAncestorSensitive(*html_element)) {
    return g_empty_string;
  }
  String value = html_element->GetRedactedInnerTextWithoutUpdate();
  return value.IsNull() ? g_empty_string : value;
}

String SandboxWorldNode::tagName(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* element = DynamicTo<Element>(node_.Get());
  return element ? element->tagName() : String();
}

String SandboxWorldNode::id(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return g_empty_string;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return g_empty_string;
  }
  const AtomicString& value = element->GetIdAttribute();
  return value.IsNull() ? g_empty_string : String(value);
}

String SandboxWorldNode::className(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return g_empty_string;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return g_empty_string;
  }
  const AtomicString& value = element->GetClassAttribute();
  return value.IsNull() ? g_empty_string : String(value);
}

SandboxWorldNode* SandboxWorldNode::body(ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? context_->Wrap(doc->body()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::documentElement(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? context_->Wrap(doc->documentElement()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::head(ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? context_->Wrap(doc->head()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::scrollingElement(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? context_->Wrap(doc->scrollingElement()) : nullptr;
}

String SandboxWorldNode::URL(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? doc->urlForBinding().GetString() : String();
}

String SandboxWorldNode::title(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (auto* doc = DynamicTo<Document>(node_.Get())) {
    String value = doc->title();
    return value.IsNull() ? g_empty_string : value;
  }
  if (auto* html_element = DynamicTo<HTMLElement>(node_.Get())) {
    const AtomicString& value =
        html_element->FastGetAttribute(html_names::kTitleAttr);
    return value.IsNull() ? g_empty_string : String(value);
  }
  return String();
}

String SandboxWorldNode::readyState(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? doc->readyState().AsString() : String();
}

String SandboxWorldNode::referrer(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  if (!doc) {
    return String();
  }
  const AtomicString& value = doc->referrer();
  return value.IsNull() ? g_empty_string : String(value);
}

String SandboxWorldNode::visibilityState(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? doc->visibilityStateAsString() : String();
}

std::optional<bool> SandboxWorldNode::hidden(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* doc = DynamicTo<Document>(node_.Get());
  return doc ? std::optional<bool>(doc->hidden()) : std::nullopt;
}

ScriptValue SandboxWorldNode::location(ScriptState* script_state,
                                       ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return ScriptValue();
  }
  v8::Isolate* isolate = script_state->GetIsolate();
  auto* doc = DynamicTo<Document>(node_.Get());
  if (!doc || !doc->GetFrame() || doc->domWindow() != context_->DomWindow()) {
    return ScriptValue::CreateNull(isolate);
  }
  TryRethrowScope rethrow_scope(isolate, exception_state);
  v8::Local<v8::Object> location_obj;
  if (!context_->CreateLocationObject(script_state).ToLocal(&location_obj)) {
    CHECK(rethrow_scope.HasCaught());
    return ScriptValue();
  }
  return ScriptValue(isolate, location_obj);
}

SandboxWorldNode* SandboxWorldNode::activeElement(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  TreeScope* tree_scope = AsTreeScope(node_.Get());
  return tree_scope ? context_->Wrap(tree_scope->activeElement()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::getElementById(
    const String& element_id,
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  TreeScope* tree_scope = AsTreeScope(node_.Get());
  return tree_scope ? context_->Wrap(
                          tree_scope->getElementById(AtomicString(element_id)))
                    : nullptr;
}

SandboxWorldNode* SandboxWorldNode::elementFromPoint(
    double x,
    double y,
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  TreeScope* tree_scope = AsTreeScope(node_.Get());
  if (!tree_scope) {
    return nullptr;
  }
  tree_scope->GetDocument().UpdateStyleAndLayout(
      DocumentUpdateReason::kInspector);
  return context_->Wrap(tree_scope->ElementFromPoint(x, y));
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::elementsFromPoint(
    double x,
    double y,
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  TreeScope* tree_scope = AsTreeScope(node_.Get());
  if (!tree_scope) {
    return result;
  }
  tree_scope->GetDocument().UpdateStyleAndLayout(
      DocumentUpdateReason::kInspector);
  for (Element* element : tree_scope->ElementsFromPoint(x, y)) {
    result.push_back(context_->Wrap(element));
  }
  return result;
}

SandboxWorldNode* SandboxWorldNode::parentNode(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->parentNode());
}

SandboxWorldNode* SandboxWorldNode::parentElement(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->parentElement());
}

SandboxWorldNode* SandboxWorldNode::firstChild(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->firstChild());
}

SandboxWorldNode* SandboxWorldNode::lastChild(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->lastChild());
}

SandboxWorldNode* SandboxWorldNode::previousSibling(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->previousSibling());
}

SandboxWorldNode* SandboxWorldNode::nextSibling(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(node_->nextSibling());
}

SandboxWorldNode* SandboxWorldNode::firstElementChild(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  return container ? context_->Wrap(ElementTraversal::FirstChild(*container))
                   : nullptr;
}

SandboxWorldNode* SandboxWorldNode::lastElementChild(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  return container ? context_->Wrap(ElementTraversal::LastChild(*container))
                   : nullptr;
}

SandboxWorldNode* SandboxWorldNode::previousElementSibling(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(ElementTraversal::PreviousSibling(*node_));
}

SandboxWorldNode* SandboxWorldNode::nextElementSibling(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(ElementTraversal::NextSibling(*node_));
}

uint32_t SandboxWorldNode::childElementCount(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return 0;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  return container ? container->childElementCount() : 0;
}

bool SandboxWorldNode::isConnected(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  return node_->isConnected();
}

bool SandboxWorldNode::contains(const SandboxWorldNode* other,
                                ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  if (!other || !other->BelongsTo(context_) || !other->node_) {
    return false;
  }
  return node_->contains(other->node_.Get());
}

SandboxWorldNode* SandboxWorldNode::getRootNode(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  return context_->Wrap(&node_->TreeRoot());
}

SandboxWorldNode* SandboxWorldNode::shadowRoot(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  return element ? context_->Wrap(element->AuthorShadowRoot()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::host(ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* shadow_root = DynamicTo<ShadowRoot>(node_.Get());
  return shadow_root ? context_->Wrap(&shadow_root->host()) : nullptr;
}

SandboxWorldNode* SandboxWorldNode::assignedSlot(
    ExceptionState& exception_state) {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  ShadowRoot* root = node_->ShadowRootOfParent();
  if (!root || root->IsUserAgent()) {
    return nullptr;
  }
  return context_->Wrap(root->AssignedSlotFor(*node_));
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::assignedNodes(
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* slot = DynamicTo<HTMLSlotElement>(node_.Get());
  if (!slot) {
    return result;
  }
  for (Node* assigned : slot->AssignedNodes()) {
    result.push_back(context_->Wrap(assigned));
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::assignedElements(
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* slot = DynamicTo<HTMLSlotElement>(node_.Get());
  if (!slot) {
    return result;
  }
  for (Node* assigned : slot->AssignedNodes()) {
    if (IsA<Element>(assigned)) {
      result.push_back(context_->Wrap(assigned));
    }
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::children(
    ExceptionState& exception_state) const {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  if (!container) {
    return result;
  }
  for (Element& child : ElementTraversal::ChildrenOf(*container)) {
    result.push_back(context_->Wrap(&child));
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::getChildNodes(
    ExceptionState& exception_state) const {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  for (Node* child = node_->firstChild(); child; child = child->nextSibling()) {
    result.push_back(context_->Wrap(child));
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::getElementsByTagName(
    const String& qualified_name,
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  if (!IsA<Document>(node_.Get()) && !IsA<Element>(node_.Get())) {
    return result;
  }
  auto* container = To<ContainerNode>(node_.Get());
  const bool match_all = (qualified_name == "*");
  const bool is_html_doc = node_->GetDocument().IsHTMLDocument();
  const String lowered_qualified_name =
      (is_html_doc && !match_all) ? qualified_name.ToAsciiLower() : String();
  for (Element& element : ElementTraversal::DescendantsOf(*container)) {
    if (match_all) {
      result.push_back(context_->Wrap(&element));
      continue;
    }
    const String& target_name = (is_html_doc && element.IsHTMLElement())
                                    ? lowered_qualified_name
                                    : qualified_name;
    if (element.TagQName().ToString() == target_name) {
      result.push_back(context_->Wrap(&element));
    }
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::getElementsByClassName(
    const String& class_names,
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  if (!IsA<Document>(node_.Get()) && !IsA<Element>(node_.Get())) {
    return result;
  }
  auto* container = To<ContainerNode>(node_.Get());
  SpaceSplitString classes{AtomicString(node_->GetDocument().InQuirksMode()
                                            ? class_names.ToAsciiLower()
                                            : class_names)};
  if (classes.size() == 0) {
    return result;
  }
  for (Element& element : ElementTraversal::DescendantsOf(*container)) {
    if (element.HasClass() && element.ClassNames().ContainsAll(classes)) {
      result.push_back(context_->Wrap(&element));
    }
  }
  return result;
}

String SandboxWorldNode::value(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (auto* element = DynamicTo<Element>(node_.Get());
      !element || IsNodeOrAncestorSensitive(*element)) {
    return String();
  }
  if (auto* input = DynamicTo<HTMLInputElement>(node_.Get())) {
    return input->Value();
  }
  if (auto* textarea = DynamicTo<HTMLTextAreaElement>(node_.Get())) {
    return textarea->Value();
  }
  if (auto* select = DynamicTo<HTMLSelectElement>(node_.Get())) {
    return select->Value();
  }
  if (auto* option = DynamicTo<HTMLOptionElement>(node_.Get())) {
    const String value = option->value();
    return value.IsNull() ? g_empty_string : value;
  }
  return String();
}

std::optional<bool> SandboxWorldNode::checked(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* input = DynamicTo<HTMLInputElement>(node_.Get());
  if (!input || IsNodeOrAncestorSensitive(*input)) {
    return std::nullopt;
  }
  mojom::blink::FormControlType type = input->FormControlType();
  if (type != mojom::blink::FormControlType::kInputCheckbox &&
      type != mojom::blink::FormControlType::kInputRadio) {
    return std::nullopt;
  }
  return input->Checked();
}

std::optional<bool> SandboxWorldNode::disabled(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  if (auto* control = DynamicTo<HTMLFormControlElement>(node_.Get())) {
    if (IsA<HTMLOutputElement>(control)) {
      return std::nullopt;
    }
    return control->FastHasAttribute(html_names::kDisabledAttr);
  }
  if (IsA<HTMLOptionElement>(node_.Get()) ||
      IsA<HTMLOptGroupElement>(node_.Get()) ||
      IsA<HTMLLinkElement>(node_.Get())) {
    return To<Element>(*node_).FastHasAttribute(html_names::kDisabledAttr);
  }
  return std::nullopt;
}

std::optional<bool> SandboxWorldNode::readOnly(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  if (IsA<HTMLInputElement>(node_.Get()) ||
      IsA<HTMLTextAreaElement>(node_.Get())) {
    return To<Element>(*node_).FastHasAttribute(html_names::kReadonlyAttr);
  }
  return std::nullopt;
}

std::optional<bool> SandboxWorldNode::required(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  if (IsA<HTMLInputElement>(node_.Get()) ||
      IsA<HTMLTextAreaElement>(node_.Get()) ||
      IsA<HTMLSelectElement>(node_.Get())) {
    return To<Element>(*node_).FastHasAttribute(html_names::kRequiredAttr);
  }
  return std::nullopt;
}

std::optional<bool> SandboxWorldNode::multiple(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  if (IsA<HTMLInputElement>(node_.Get()) ||
      IsA<HTMLSelectElement>(node_.Get())) {
    return To<Element>(*node_).FastHasAttribute(html_names::kMultipleAttr);
  }
  return std::nullopt;
}

std::optional<bool> SandboxWorldNode::selected(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* option = DynamicTo<HTMLOptionElement>(node_.Get());
  if (!option || IsNodeOrAncestorSensitive(*option)) {
    return std::nullopt;
  }
  if (HTMLSelectElement* select = option->OwnerSelectElement();
      select && IsNodeOrAncestorSensitive(*select)) {
    return std::nullopt;
  }
  return option->Selected();
}

std::optional<int32_t> SandboxWorldNode::selectedIndex(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* select = DynamicTo<HTMLSelectElement>(node_.Get());
  if (!select || IsNodeOrAncestorSensitive(*select)) {
    return std::nullopt;
  }
  return select->selectedIndex();
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::options(
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* select = DynamicTo<HTMLSelectElement>(node_.Get());
  if (!select) {
    return result;
  }
  for (HTMLOptionElement& option : select->GetOptionList()) {
    result.push_back(context_->Wrap(&option));
  }
  return result;
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::selectedOptions(
    ExceptionState& exception_state) {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* select = DynamicTo<HTMLSelectElement>(node_.Get());
  if (!select || IsNodeOrAncestorSensitive(*select)) {
    return result;
  }
  for (HTMLOptionElement& option : select->GetOptionList()) {
    if (option.Selected()) {
      result.push_back(context_->Wrap(&option));
    }
  }
  return result;
}

String SandboxWorldNode::placeholder(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsA<HTMLInputElement>(node_.Get()) ||
      IsA<HTMLTextAreaElement>(node_.Get())) {
    const AtomicString& value =
        To<Element>(*node_).FastGetAttribute(html_names::kPlaceholderAttr);
    return value.IsNull() ? g_empty_string : String(value);
  }
  return String();
}

String SandboxWorldNode::type(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (auto* control = DynamicTo<HTMLFormControlElement>(node_.Get())) {
    return control->type();
  }
  return String();
}

String SandboxWorldNode::name(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsA<HTMLFormControlElement>(node_.Get()) ||
      IsA<HTMLFormElement>(node_.Get()) ||
      IsA<HTMLAnchorElement>(node_.Get()) ||
      IsA<HTMLIFrameElement>(node_.Get()) ||
      IsA<HTMLMetaElement>(node_.Get())) {
    const AtomicString& value = To<Element>(*node_).GetNameAttribute();
    return value.IsNull() ? g_empty_string : String(value);
  }
  return String();
}

String SandboxWorldNode::href(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (auto* base = DynamicTo<HTMLBaseElement>(node_.Get())) {
    const String url = base->href();
    return url.IsNull() ? g_empty_string : url;
  }
  if (auto* anchor = DynamicTo<HTMLAnchorElementBase>(node_.Get())) {
    const String url = anchor->href();
    return url.IsNull() ? g_empty_string : url;
  }
  if (IsA<HTMLLinkElement>(node_.Get())) {
    const String url =
        To<Element>(*node_).GetURLAttribute(html_names::kHrefAttr);
    return url.IsNull() ? g_empty_string : url;
  }
  return String();
}

String SandboxWorldNode::src(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsA<HTMLImageElement>(node_.Get()) ||
      IsA<HTMLScriptElement>(node_.Get()) ||
      IsA<HTMLIFrameElement>(node_.Get()) ||
      IsA<HTMLMediaElement>(node_.Get()) ||
      IsA<HTMLSourceElement>(node_.Get()) ||
      IsA<HTMLInputElement>(node_.Get()) ||
      IsA<HTMLEmbedElement>(node_.Get()) ||
      IsA<HTMLTrackElement>(node_.Get())) {
    const String url =
        To<Element>(*node_).GetURLAttribute(html_names::kSrcAttr);
    return url.IsNull() ? g_empty_string : url;
  }
  return String();
}

String SandboxWorldNode::alt(ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  if (IsA<HTMLImageElement>(node_.Get()) || IsA<HTMLAreaElement>(node_.Get()) ||
      IsA<HTMLInputElement>(node_.Get())) {
    const AtomicString& value =
        To<Element>(*node_).FastGetAttribute(html_names::kAltAttr);
    return value.IsNull() ? g_empty_string : String(value);
  }
  return String();
}

std::optional<int32_t> SandboxWorldNode::tabIndex(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  if (IsA<HTMLElement>(node_.Get()) || IsA<SVGElement>(node_.Get()) ||
      IsA<MathMLElement>(node_.Get())) {
    return To<Element>(*node_).tabIndex();
  }
  return std::nullopt;
}

bool SandboxWorldNode::hasAttribute(const String& name,
                                    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  return element && element->hasAttribute(AtomicString(name));
}

String SandboxWorldNode::getAttribute(const String& name,
                                      ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return String();
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return String();
  }
  if (IsNodeOrAncestorSensitive(*element) &&
      EqualIgnoringAsciiCase(name, "value")) {
    return String();
  }
  return element->getAttribute(AtomicString(name));
}

Vector<String> SandboxWorldNode::getAttributeNames(
    ExceptionState& exception_state) const {
  Vector<String> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  if (auto* element = DynamicTo<Element>(node_.Get())) {
    for (const AtomicString& name : element->getAttributeNames()) {
      result.push_back(name);
    }
  }
  return result;
}

ScriptValue SandboxWorldNode::dataset(ScriptState* script_state,
                                      ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return ScriptValue();
  }
  v8::Isolate* isolate = script_state->GetIsolate();
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return ScriptValue::CreateNull(isolate);
  }
  v8::Local<v8::Context> v8_context = script_state->GetContext();
  v8::Local<v8::Object> dataset_object = v8::Object::New(isolate);
  TryRethrowScope rethrow_scope(isolate, exception_state);
  // Read Element::Attributes() directly instead of element->dataset() so we
  // never allocate NodeRareData in the main world or create a DOMStringMap
  // wrapper (SetSoleWrapperTypeForSandboxWorld allows only SandboxWorldNode).
  for (const Attribute& attr : element->Attributes()) {
    if (!IsDatasetAttribute(attr)) {
      continue;
    }
    String key = ConvertDataAttributeToDatasetKey(attr.LocalName());
    if (!dataset_object
             ->CreateDataProperty(v8_context, V8String(isolate, key),
                                  V8String(isolate, attr.Value()))
             .FromMaybe(false)) {
      CHECK(rethrow_scope.HasCaught());
      return ScriptValue();
    }
  }
  if (!dataset_object
           ->SetIntegrityLevel(v8_context, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    CHECK(rethrow_scope.HasCaught());
    return ScriptValue();
  }
  return ScriptValue(isolate, dataset_object);
}

SandboxWorldNode* SandboxWorldNode::querySelector(
    const String& selectors,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  if (!container) {
    return nullptr;
  }
  // A DOMException is a real binding. Record the failure in a dummy exception
  // state, then throw a plain TypeError.
  DummyExceptionStateForTesting selector_exception_state;
  Element* element = container->QuerySelector(AtomicString(selectors),
                                              selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return nullptr;
  }
  return context_->Wrap(element);
}

HeapVector<Member<SandboxWorldNode>> SandboxWorldNode::querySelectorAll(
    const String& selectors,
    ExceptionState& exception_state) const {
  HeapVector<Member<SandboxWorldNode>> result;
  if (!CheckWorldIsAlive(exception_state)) {
    return result;
  }
  auto* container = DynamicTo<ContainerNode>(node_.Get());
  if (!container) {
    return result;
  }
  DummyExceptionStateForTesting selector_exception_state;
  StaticElementList* elements = container->QuerySelectorAll(
      AtomicString(selectors), selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return result;
  }
  if (!elements) {
    return result;
  }
  for (unsigned i = 0; i < elements->length(); ++i) {
    result.push_back(context_->Wrap(elements->item(i)));
  }
  return result;
}

void SandboxWorldNode::Detach() {
  node_ = nullptr;
}

SandboxWorldNode* SandboxWorldNode::closest(
    const String& selectors,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return nullptr;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return nullptr;
  }
  DummyExceptionStateForTesting selector_exception_state;
  Element* match =
      element->closest(AtomicString(selectors), selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return nullptr;
  }
  return context_->Wrap(match);
}

bool SandboxWorldNode::matches(const String& selectors,
                               ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return false;
  }
  DummyExceptionStateForTesting selector_exception_state;
  bool result =
      element->matches(AtomicString(selectors), selector_exception_state);
  if (selector_exception_state.HadException()) {
    exception_state.ThrowTypeError(selector_exception_state.Message());
    return false;
  }
  return result;
}

ScriptValue SandboxWorldNode::getBoundingClientRect(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return ScriptValue();
  }
  v8::Isolate* isolate = script_state->GetIsolate();
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return ScriptValue::CreateNull(isolate);
  }
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  gfx::RectF rect = element->GetBoundingClientRectNoLifecycleUpdate();

  TryRethrowScope rethrow_scope(isolate, exception_state);
  v8::Local<v8::Object> obj;
  if (!CreateFrozenRectObject(isolate, script_state->GetContext(), rect)
           .ToLocal(&obj)) {
    CHECK(rethrow_scope.HasCaught());
    return ScriptValue();
  }
  return ScriptValue(isolate, obj);
}

ScriptValue SandboxWorldNode::getClientRects(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return ScriptValue();
  }
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> ctx = script_state->GetContext();
  v8::Context::Scope context_scope(ctx);
  TryRethrowScope rethrow_scope(isolate, exception_state);
  Vector<gfx::RectF> rects;
  if (auto* element = DynamicTo<Element>(node_.Get())) {
    element->GetDocument().UpdateStyleAndLayoutForNode(
        element, DocumentUpdateReason::kInspector);
    rects = element->GetClientRectsNoAdjustment();
    if (!rects.empty()) {
      LayoutObject* layout_object = element->GetLayoutObject();
      CHECK(layout_object);
      for (gfx::RectF& rect : rects) {
        element->GetDocument().AdjustRectForScrollAndAbsoluteZoom(
            rect, *layout_object);
      }
    }
  }
  v8::Local<v8::Array> array =
      v8::Array::New(isolate, base::checked_cast<int>(rects.size()));
  for (uint32_t i = 0; i < rects.size(); ++i) {
    v8::Local<v8::Object> rect_obj;
    if (!CreateFrozenRectObject(isolate, ctx, rects[i]).ToLocal(&rect_obj) ||
        !array->CreateDataProperty(ctx, i, rect_obj).FromMaybe(false)) {
      CHECK(rethrow_scope.HasCaught());
      return ScriptValue();
    }
  }
  if (!array->SetIntegrityLevel(ctx, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    CHECK(rethrow_scope.HasCaught());
    return ScriptValue();
  }
  return ScriptValue(isolate, array);
}

std::optional<int32_t> SandboxWorldNode::scrollWidth(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  return IsNodeOrAncestorSensitive(*element) ? element->clientWidth()
                                             : element->scrollWidth();
}

std::optional<int32_t> SandboxWorldNode::scrollHeight(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  return IsNodeOrAncestorSensitive(*element) ? element->clientHeight()
                                             : element->scrollHeight();
}

std::optional<double> SandboxWorldNode::scrollTop(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  // Update style and layout before checking sensitivity so
  // `-webkit-text-security` latching and assigned-slot data are up to date.
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  if (IsNodeOrAncestorSensitive(*element)) {
    return 0.0;
  }
  return element->scrollTop();
}

std::optional<double> SandboxWorldNode::scrollLeft(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  // Update style and layout before checking sensitivity so
  // `-webkit-text-security` latching and assigned-slot data are up to date.
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  if (IsNodeOrAncestorSensitive(*element)) {
    return 0.0;
  }
  return element->scrollLeft();
}

std::optional<int32_t> SandboxWorldNode::clientWidth(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  return element->clientWidth();
}

std::optional<int32_t> SandboxWorldNode::clientHeight(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* element = DynamicTo<Element>(node_.Get());
  if (!element) {
    return std::nullopt;
  }
  element->GetDocument().UpdateStyleAndLayoutForNode(
      element, DocumentUpdateReason::kInspector);
  return element->clientHeight();
}

std::optional<int32_t> SandboxWorldNode::offsetWidth(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* html_element = DynamicTo<HTMLElement>(node_.Get());
  if (!html_element) {
    return std::nullopt;
  }
  html_element->GetDocument().UpdateStyleAndLayoutForNode(
      html_element, DocumentUpdateReason::kInspector);
  return html_element->offsetWidthForBinding();
}

std::optional<int32_t> SandboxWorldNode::offsetHeight(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* html_element = DynamicTo<HTMLElement>(node_.Get());
  if (!html_element) {
    return std::nullopt;
  }
  html_element->GetDocument().UpdateStyleAndLayoutForNode(
      html_element, DocumentUpdateReason::kInspector);
  return html_element->offsetHeightForBinding();
}

std::optional<int32_t> SandboxWorldNode::offsetTop(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* html_element = DynamicTo<HTMLElement>(node_.Get());
  if (!html_element) {
    return std::nullopt;
  }
  html_element->GetDocument().UpdateStyleAndLayoutForNode(
      html_element, DocumentUpdateReason::kInspector);
  return html_element->offsetTopForBinding();
}

std::optional<int32_t> SandboxWorldNode::offsetLeft(
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return std::nullopt;
  }
  auto* html_element = DynamicTo<HTMLElement>(node_.Get());
  if (!html_element) {
    return std::nullopt;
  }
  html_element->GetDocument().UpdateStyleAndLayoutForNode(
      html_element, DocumentUpdateReason::kInspector);
  return html_element->offsetLeftForBinding();
}

bool SandboxWorldNode::checkVisibility(CheckVisibilityOptions* options,
                                       ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  CHECK(options);
  auto* element = DynamicTo<Element>(node_.Get());
  return element && element->checkVisibility(options);
}

ScriptValue SandboxWorldNode::AnonymousNamedGetter(
    ScriptState* script_state,
    const AtomicString& name,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return ScriptValue();
  }
  TryRethrowScope rethrow_scope(script_state->GetIsolate(), exception_state);
  return context_->ObjectMirror()->GetNodeExpandoProperty(node_, name);
}

bool SandboxWorldNode::NamedPropertyQuery(
    const AtomicString& name,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return false;
  }
  TryRethrowScope rethrow_scope(context_->GetScriptState()->GetIsolate(),
                                exception_state);
  return context_->ObjectMirror()->HasNodeExpandoProperty(node_, name);
}

void SandboxWorldNode::NamedPropertyEnumerator(
    Vector<String>& names,
    ExceptionState& exception_state) const {
  if (!CheckWorldIsAlive(exception_state)) {
    return;
  }
  TryRethrowScope rethrow_scope(context_->GetScriptState()->GetIsolate(),
                                exception_state);
  context_->ObjectMirror()->EnumerateNodeExpandoNames(node_, names);
}

void SandboxWorldNode::Trace(Visitor* visitor) const {
  visitor->Trace(context_);
  visitor->Trace(node_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
