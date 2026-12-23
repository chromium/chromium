/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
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
 *
 */

#include "third_party/blink/renderer/core/html/forms/text_control_element.h"

#include "base/no_destructor.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_selection_mode.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/opaque_range.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/editing_behavior.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/iterators/character_iterator.h"
#include "third_party/blink/renderer/core/editing/iterators/text_iterator.h"
#include "third_party/blink/renderer/core/editing/position.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/editing/set_selection_options.h"
#include "third_party/blink/renderer/core/editing/spellcheck/spell_checker.h"
#include "third_party/blink/renderer/core/editing/text_affinity.h"
#include "third_party/blink/renderer/core/editing/visible_position.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/custom_password_heuristics.h"
#include "third_party/blink/renderer/core/html/forms/form_data.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/text_control_inner_elements.h"
#include "third_party/blink/renderer/core/html/html_br_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/layout/inline/fragment_items.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/inline/offset_mapping.h"
#include "third_party/blink/renderer/core/layout/layout_block_flow.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/bindings/exception_messages.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

Position GetNextSoftBreak(const OffsetMapping& mapping, InlineCursor& cursor) {
  while (cursor) {
    DCHECK(cursor.Current().IsLineBox()) << cursor;
    const auto* break_token = cursor.Current().GetInlineBreakToken();
    cursor.MoveToNextLine();
    // We don't need to emit a LF for the last line.
    if (!cursor)
      return Position();
    if (break_token && !break_token->IsForcedBreak())
      return mapping.GetFirstPosition(break_token->StartTextOffset());
  }
  return Position();
}

void AppendWrappedNode(const Element& container,
                       const Node& node,
                       const OffsetMapping& mapping,
                       InlineCursor& cursor,
                       Position& break_position,
                       StringBuilder& result) {
  if (IsA<HTMLBRElement>(node)) {
    if (!TextControlElement::IsPlaceholderBreakElement(&node)) {
      result.Append(uchar::kLineFeed);
    } else {
      DCHECK_EQ(&node, container.lastChild());
    }
  } else if (auto* text_node = DynamicTo<Text>(node)) {
    String data = text_node->data();
    unsigned length = data.length();
    unsigned position = 0;
    while (break_position.AnchorNode() == node &&
           static_cast<unsigned>(break_position.OffsetInContainerNode()) <=
               length) {
      unsigned break_offset = break_position.OffsetInContainerNode();
      if (break_offset > position) {
        result.Append(data, position, break_offset - position);
        position = break_offset;
        result.Append(uchar::kLineFeed);
      }
      break_position = GetNextSoftBreak(mapping, cursor);
    }
    result.Append(data, position, length - position);
  }
  while (break_position.AnchorNode() == node) {
    break_position = GetNextSoftBreak(mapping, cursor);
  }
}

void AppendText(const String& value,
                wtf_size_t start,
                wtf_size_t limit,
                ContainerNode& container) {
  Document& doc = container.GetDocument();
  constexpr wtf_size_t kTextChunkSize = 8192u;
  for (wtf_size_t i = start; i < limit; i += kTextChunkSize) {
    container.AppendChild(Text::Create(
        doc, value.substr(i, std::min(limit - i, kTextChunkSize))));
  }
}

}  // namespace

TextControlElement::TextControlElement(const QualifiedName& tag_name,
                                       Document& doc)
    : HTMLFormControlElementWithState(tag_name, doc),
      cached_selection_start_(0),
      cached_selection_end_(0),
      last_change_was_user_edit_(false) {
  cached_selection_direction_ =
      doc.GetFrame() && doc.GetFrame()
                            ->GetEditor()
                            .Behavior()
                            .ShouldConsiderSelectionAsDirectional()
          ? kSelectionHasForwardDirection
          : kSelectionHasNoDirection;
}

TextControlElement::~TextControlElement() = default;

bool TextControlElement::DispatchFocusEvent(
    Element* old_focused_element,
    mojom::blink::FocusType type,
    InputDeviceCapabilities* source_capabilities) {
  if (SupportsPlaceholder())
    UpdatePlaceholderVisibility();
  return HTMLFormControlElementWithState::DispatchFocusEvent(
      old_focused_element, type, source_capabilities);
}

void TextControlElement::DispatchBlurEvent(
    Element* new_focused_element,
    mojom::blink::FocusType type,
    InputDeviceCapabilities* source_capabilities) {
  if (SupportsPlaceholder())
    UpdatePlaceholderVisibility();
  HandleBlurEvent();
  HTMLFormControlElementWithState::DispatchBlurEvent(new_focused_element, type,
                                                     source_capabilities);
}

void TextControlElement::DefaultEventHandler(Event& event) {
  // OpaqueRange snapshots on beforeinput and commits after the value
  // mutation, ensuring updates are visible before input listeners run.
  if (RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()) &&
      event.type() == event_type_names::kBeforeinput && event.IsInputEvent()) {
    CaptureOpaqueRangePreEdit();
  }

  if (!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled()) {
    if (event.type() == event_type_names::kWebkitEditableContentChanged &&
        GetLayoutObject() && GetLayoutObject()->IsTextControl()) {
      last_change_was_user_edit_ = !GetDocument().IsRunningExecCommand();
      if (last_change_was_user_edit_) {
        SetUserHasEditedTheField();
      }

      if (IsFocused()) {
        // Updating the cache in SelectionChanged() isn't enough because
        // SelectionChanged() is not called if:
        // - Text nodes in the inner-editor is split to multiple, and
        // - The caret is on the beginning of a Text node, and its previous node
        //   is updated, or
        // - The caret is on the end of a text node, and its next node is
        // updated.
        ComputedSelection computed_selection;
        ComputeSelection(kStart | kEnd | kDirection, computed_selection);
        CacheSelection(computed_selection.start, computed_selection.end,
                       computed_selection.direction);
      } else {
        // If the element is not focused, the selection cache is not updated
        // during text mutations because the global Selection doesn't point to
        // this element. This can cause the cache to exceed the new text length.
        // We clamp the cache here to prevent out-of-bounds index crashes.
        // Note: While this doesn't perfectly adjust selection offsets (e.g. if
        // text is deleted from the beginning), it is sufficient to prevent
        // crashes in rare non-focused edit cases.
        unsigned len = InnerEditorValue().length();
        if (cached_selection_start_ > len || cached_selection_end_ > len) {
          CacheSelection(std::min(cached_selection_start_, len),
                         std::min(cached_selection_end_, len),
                         cached_selection_direction_);
        }
      }

      SubtreeHasChanged();
      return;
    }
  }

  HTMLFormControlElementWithState::DefaultEventHandler(event);
}

void TextControlElement::NotifyEditableContentChanged() {
  CHECK(RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled());
  if (GetLayoutObject() && GetLayoutObject()->IsTextControl()) {
    last_change_was_user_edit_ = !GetDocument().IsRunningExecCommand();
    if (last_change_was_user_edit_) {
      SetUserHasEditedTheField();
    }

    if (IsFocused()) {
      // Updating the cache in SelectionChanged() isn't enough because
      // SelectionChanged() is not called if:
      // - Text nodes in the inner-editor is split to multiple, and
      // - The caret is on the beginning of a Text node, and its previous node
      //   is updated, or
      // - The caret is on the end of a text node, and its next node is updated.
      ComputedSelection computed_selection;
      ComputeSelection(kStart | kEnd | kDirection, computed_selection);
      CacheSelection(computed_selection.start, computed_selection.end,
                     computed_selection.direction);
    } else {
      // If the element is not focused, the selection cache is not updated
      // during text mutations because the global Selection doesn't point to
      // this element. This can cause the cache to exceed the new text length.
      // We clamp the cache here to prevent out-of-bounds index crashes.
      // Note: While this doesn't perfectly adjust selection offsets (e.g. if
      // text is deleted from the beginning), it is sufficient to prevent
      // crashes in rare non-focused edit cases.
      unsigned len = InnerEditorValue().length();
      if (cached_selection_start_ > len || cached_selection_end_ > len) {
        CacheSelection(std::min(cached_selection_start_, len),
                       std::min(cached_selection_end_, len),
                       cached_selection_direction_);
      }
    }

    SubtreeHasChanged();
  }
}

void TextControlElement::ForwardEvent(Event& event) {
  if (event.type() == event_type_names::kBlur ||
      event.type() == event_type_names::kFocus)
    return;
  if (auto* inner_editor = InnerEditorElement()) {
    inner_editor->DefaultEventHandler(event);
  }
}

String TextControlElement::StrippedPlaceholder() const {
  // According to the HTML5 specification, we need to remove CR and LF from
  // the attribute value.
  const AtomicString& attribute_value =
      FastGetAttribute(html_names::kPlaceholderAttr);
  if (!attribute_value.contains(uchar::kLineFeed) &&
      !attribute_value.contains(uchar::kCarriageReturn)) {
    return attribute_value;
  }

  StringBuilder stripped;
  unsigned length = attribute_value.length();
  stripped.ReserveCapacity(length);
  for (unsigned i = 0; i < length; ++i) {
    UChar character = attribute_value[i];
    if (character == uchar::kLineFeed || character == uchar::kCarriageReturn) {
      continue;
    }
    stripped.Append(character);
  }
  return stripped.ReleaseString();
}

bool TextControlElement::PlaceholderShouldBeVisible() const {
  return SuggestedValue().empty() && SupportsPlaceholder() &&
         FastHasAttribute(html_names::kPlaceholderAttr) &&
         IsInnerEditorValueEmpty();
}

HTMLElement* TextControlElement::PlaceholderElement() const {
  ShadowRoot* root = UserAgentShadowRoot();
  if (!root) {
    return nullptr;
  }
  if (!SupportsPlaceholder())
    return nullptr;
  auto* element = root->getElementById(shadow_element_names::kIdPlaceholder);
  CHECK(!element || IsA<HTMLElement>(element));
  return To<HTMLElement>(element);
}

void TextControlElement::UpdatePlaceholderVisibility() {
  bool place_holder_was_visible = IsPlaceholderVisible();
  HTMLElement* placeholder = PlaceholderElement();
  if (!placeholder) {
    if (!InnerEditorElement()) {
      // The place holder visibility needs to be updated as it may be used by
      // CSS selectors.
      SetPlaceholderVisibility(PlaceholderShouldBeVisible());
      return;
    }
    placeholder = UpdatePlaceholderText();
  }
  SetPlaceholderVisibility(PlaceholderShouldBeVisible());

  if (placeholder) {
    placeholder->SetInlineStyleProperty(
        CSSPropertyID::kDisplay,
        // The placeholder "element" is used to display both the placeholder
        // "value" and the suggested value. Which is why even if the placeholder
        // value is not visible, we still show the placeholder element during a
        // preview state so that the suggested value becomes visible. This
        // mechanism will change, since Autofill previews are expected to move
        // to the browser process (as per crbug.com/1474969).
        IsPlaceholderVisible() || !SuggestedValue().IsNull()
            ? CSSValueID::kBlock
            : CSSValueID::kNone,
        true);
  }

  // If there was a visibility change not caused by the suggested value, set
  // that the pseudo state changed.
  if (place_holder_was_visible != IsPlaceholderVisible() &&
      SuggestedValue().empty()) {
    PseudoStateChanged(CSSSelector::kPseudoPlaceholderShown);
  }
}

void TextControlElement::UpdatePlaceholderShadowPseudoId(
    HTMLElement& placeholder) {
  if (suggested_value_.empty()) {
    // Reset the pseudo-id for placeholders to use the appropriated style
    placeholder.SetShadowPseudoId(
        shadow_element_names::kPseudoInputPlaceholder);
  } else {
    // Set the pseudo-id for suggested values to use the appropriated style.
    placeholder.SetShadowPseudoId(
        shadow_element_names::kPseudoInternalInputSuggested);
  }
}

void TextControlElement::setSelectionStart(unsigned start) {
  setSelectionRangeForBinding(start, std::max(start, selectionEnd()),
                              selectionDirection());
}

void TextControlElement::setSelectionEnd(unsigned end) {
  setSelectionRangeForBinding(std::min(end, selectionStart()), end,
                              selectionDirection());
}

void TextControlElement::setSelectionDirection(const String& direction) {
  setSelectionRangeForBinding(selectionStart(), selectionEnd(), direction);
}

void TextControlElement::select() {
  setSelectionRangeForBinding(0, std::numeric_limits<unsigned>::max());
  // Avoid SelectionBehaviorOnFocus::Restore, which scrolls containers to show
  // the selection.
  Focus(FocusParams(SelectionBehaviorOnFocus::kNone,
                    mojom::blink::FocusType::kScript, nullptr,
                    FocusOptions::Create()));
  RestoreCachedSelection();
}

void TextControlElement::SetValueBeforeFirstUserEditIfNotSet() {
  if (!value_before_first_user_edit_.IsNull())
    return;
  String value = this->Value();
  value_before_first_user_edit_ = value.IsNull() ? g_empty_string : value;
}

void TextControlElement::CheckIfValueWasReverted(const String& value) {
  DCHECK(!value_before_first_user_edit_.IsNull())
      << "setValueBeforeFirstUserEditIfNotSet should be called beforehand.";
  String non_null_value = value.IsNull() ? g_empty_string : value;
  if (value_before_first_user_edit_ == non_null_value)
    ClearValueBeforeFirstUserEdit();
}

void TextControlElement::ClearValueBeforeFirstUserEdit() {
  value_before_first_user_edit_ = String();
}

void TextControlElement::SetFocused(bool flag,
                                    mojom::blink::FocusType focus_type,
                                    BlurEventBehavior blur_event_behavior) {
  HTMLFormControlElementWithState::SetFocused(flag, focus_type,
                                              blur_event_behavior);

  if (!flag) {
    if (blur_event_behavior != BlurEventBehavior::kDropWhenRemoving) {
      DispatchFormControlChangeEvent();
    } else {
      ClearValueBeforeFirstUserEdit();
    }
  }

  if (auto* inner_editor = InnerEditorElement())
    inner_editor->FocusChanged();
}

void TextControlElement::DispatchFormControlChangeEvent() {
  if (!value_before_first_user_edit_.IsNull() &&
      !EqualIgnoringNullity(value_before_first_user_edit_, Value())) {
    // We need to clear after checking the condition, because clearing
    // changes Value().
    ClearValueBeforeFirstUserEdit();
    DispatchChangeEvent();
  } else {
    ClearValueBeforeFirstUserEdit();
  }
}

void TextControlElement::EnqueueChangeEvent() {
  if (!value_before_first_user_edit_.IsNull() &&
      !EqualIgnoringNullity(value_before_first_user_edit_, Value())) {
    Event* event = Event::CreateBubble(event_type_names::kChange);
    event->SetTarget(this);
    GetDocument().EnqueueAnimationFrameEvent(event);
  }
  ClearValueBeforeFirstUserEdit();
}

void TextControlElement::setRangeText(const String& replacement,
                                      ExceptionState& exception_state) {
  setRangeText(replacement, selectionStart(), selectionEnd(),
               V8SelectionMode(V8SelectionMode::Enum::kPreserve),
               exception_state);
}

void TextControlElement::setRangeText(const String& replacement,
                                      unsigned start,
                                      unsigned end,
                                      const V8SelectionMode& selection_mode,
                                      ExceptionState& exception_state) {
  if (start > end) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        Format("The provided start value ({}) is larger than the provided end "
               "value ({}).",
               start, end));
    return;
  }
  if (OpenShadowRoot())
    return;

  String original_text = InnerEditorValue();
  unsigned text_length = original_text.length();
  unsigned replacement_length = replacement.length();
  unsigned new_selection_start = selectionStart();
  unsigned new_selection_end = selectionEnd();

  start = std::min(start, text_length);
  end = std::min(end, text_length);

  StringBuilder text;
  text.Append(StringView(original_text, 0, start));
  text.Append(replacement);
  text.Append(StringView(original_text, end));

  // Suppress SetValue()’s automatic full-value diff within this scope to avoid
  // emitting a duplicate OpaqueRange update; then commit the precise
  // programmatic edit.
  {
    ScopedSkipValueAutoDiff skip_value_auto_diff(*this);
    SetValue(text.ReleaseString(), TextFieldEventBehavior::kDispatchNoEvent,
             TextControlSetValueSelection::kDoNotSet);
    if (RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext())) {
      CommitProgrammaticOpaqueRangeEdit(original_text, start, end);
    }
  }

  switch (selection_mode.AsEnum()) {
    case V8SelectionMode::Enum::kSelect:
      new_selection_start = start;
      new_selection_end = start + replacement_length;
      break;
    case V8SelectionMode::Enum::kStart:
      new_selection_start = new_selection_end = start;
      break;
    case V8SelectionMode::Enum::kEnd:
      new_selection_start = new_selection_end = start + replacement_length;
      break;
    case V8SelectionMode::Enum::kPreserve: {
      int delta = replacement_length - (end - start);

      if (new_selection_start > end)
        new_selection_start += delta;
      else if (new_selection_start > start)
        new_selection_start = start;

      if (new_selection_end > end)
        new_selection_end += delta;
      else if (new_selection_end > start)
        new_selection_end = start + replacement_length;
      break;
    }
  }

  setSelectionRangeForBinding(new_selection_start, new_selection_end);
}

void TextControlElement::setSelectionRangeForBinding(
    unsigned start,
    unsigned end,
    const String& direction_string) {
  TextFieldSelectionDirection direction = kSelectionHasNoDirection;
  if (direction_string == "forward")
    direction = kSelectionHasForwardDirection;
  else if (direction_string == "backward")
    direction = kSelectionHasBackwardDirection;
  if (SetSelectionRange(start, end, direction))
    ScheduleSelectEvent();
}

static Position PositionForIndex(HTMLElement* inner_editor, unsigned index) {
  if (index == 0) {
    Node* node = NodeTraversal::Next(*inner_editor, inner_editor);
    if (node && node->IsTextNode())
      return Position(node, 0);
    return Position(inner_editor, 0);
  }
  unsigned remaining_characters_to_move_forward = index;
  Node* last_br_or_text = inner_editor;
  for (Node& node : NodeTraversal::DescendantsOf(*inner_editor)) {
    if (node.HasTagName(html_names::kBrTag)) {
      if (remaining_characters_to_move_forward == 0)
        return Position::BeforeNode(node);
      --remaining_characters_to_move_forward;
      last_br_or_text = &node;
      continue;
    }

    if (auto* text = DynamicTo<Text>(node)) {
      if (remaining_characters_to_move_forward < text->length())
        return Position(text, remaining_characters_to_move_forward);
      remaining_characters_to_move_forward -= text->length();
      last_br_or_text = &node;
      continue;
    }

    NOTREACHED();
  }
  DCHECK(last_br_or_text);
  return LastPositionInOrAfterNode(*last_br_or_text);
}

unsigned TextControlElement::IndexForPosition(HTMLElement* inner_editor,
                                              const Position& passed_position) {
  if (!inner_editor || !inner_editor->contains(passed_position.AnchorNode()) ||
      passed_position.IsNull())
    return 0;

  if (Position::BeforeNode(*inner_editor) == passed_position)
    return 0;

  unsigned index = 0;
  Node* start_node = passed_position.ComputeNodeBeforePosition();
  if (!start_node)
    start_node = passed_position.ComputeContainerNode();
  if (start_node == inner_editor && passed_position.IsAfterAnchor())
    start_node = inner_editor->lastChild();
  DCHECK(start_node);
  DCHECK(inner_editor->contains(start_node));

  for (Node* node = start_node; node;
       node = NodeTraversal::Previous(*node, inner_editor)) {
    if (auto* text_node = DynamicTo<Text>(node)) {
      wtf_size_t length = text_node->length();
      if (node == passed_position.ComputeContainerNode())
        index += std::min(length, passed_position.OffsetInContainerNode());
      else
        index += length;
      // Disregard the last auto added placeholder BrTag.
    } else if (node->HasTagName(html_names::kBrTag) &&
               node != inner_editor->lastChild()) {
      ++index;
    }
  }

  return index;
}

unsigned TextControlElement::IndexForPosition(
    const Position& editor_position) const {
  return IndexForPosition(InnerEditorElement(), editor_position);
}

bool TextControlElement::ShouldApplySelectionCache() const {
  const auto& doc = GetDocument();
  return doc.FocusedElement() != this || doc.ShouldUpdateSelectionAfterLayout();
}

bool TextControlElement::SetSelectionRange(
    unsigned start,
    unsigned end,
    TextFieldSelectionDirection direction) {
  if (OpenShadowRoot() || !IsTextControl())
    return false;
  HTMLElement* inner_editor = EnsureInnerEditorElement();
  const unsigned editor_value_length = InnerEditorValue().length();
  end = std::min(end, editor_value_length);
  start = std::min(start, end);
  LocalFrame* frame = GetDocument().GetFrame();
  if (direction == kSelectionHasNoDirection && frame &&
      frame->GetEditor().Behavior().ShouldConsiderSelectionAsDirectional())
    direction = kSelectionHasForwardDirection;
  bool did_change = CacheSelection(start, end, direction);

  // TODO(crbug.com/927646): The focused element should always be connected, but
  // we fail to ensure so in some cases. Fix it.
  if (ShouldApplySelectionCache() || !isConnected()) {
    if (did_change) {
      ScheduleSelectionchangeEventOnThisOrDocument();
    }
    return did_change;
  }

  if (!frame || !inner_editor) {
    if (did_change) {
      ScheduleSelectionchangeEventOnThisOrDocument();
    }
    return did_change;
  }

  Position start_position = PositionForIndex(inner_editor, start);
  Position end_position =
      start == end ? start_position : PositionForIndex(inner_editor, end);

  DCHECK_EQ(start, IndexForPosition(inner_editor, start_position));
  DCHECK_EQ(end, IndexForPosition(inner_editor, end_position));

#if DCHECK_IS_ON()
  // startPosition and endPosition can be null position for example when
  // "-webkit-user-select: none" style attribute is specified.
  if (start_position.IsNotNull() && end_position.IsNotNull()) {
    DCHECK_EQ(start_position.AnchorNode()->OwnerShadowHost(), this);
    DCHECK_EQ(end_position.AnchorNode()->OwnerShadowHost(), this);
  }
#endif  // DCHECK_IS_ON()
  frame->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(direction == kSelectionHasBackwardDirection
                        ? end_position
                        : start_position)
          .Extend(direction == kSelectionHasBackwardDirection ? start_position
                                                              : end_position)
          .Build(),
      SetSelectionOptions::Builder()
          .SetShouldCloseTyping(true)
          .SetShouldClearTypingStyle(true)
          .SetDoNotSetFocus(true)
          .SetIsDirectional(direction != kSelectionHasNoDirection)
          .SetShouldNotifySelectionControllerOfUnchangedSelection(true)
          .Build());
  return did_change;
}

bool TextControlElement::CacheSelection(unsigned start,
                                        unsigned end,
                                        TextFieldSelectionDirection direction) {
  DCHECK_LE(start, end);
  bool did_change = cached_selection_start_ != start ||
                    cached_selection_end_ != end ||
                    cached_selection_direction_ != direction;
  cached_selection_start_ = start;
  cached_selection_end_ = end;
  cached_selection_direction_ = direction;
  return did_change;
}

VisiblePosition TextControlElement::VisiblePositionForIndex(int index) const {
  if (index <= 0)
    return VisiblePosition::FirstPositionInNode(*InnerEditorElement());
  Position start, end;
  bool selected = Range::selectNodeContents(InnerEditorElement(), start, end);
  if (!selected)
    return VisiblePosition();
  CharacterIterator it(start, end);
  it.Advance(index - 1);
  return CreateVisiblePosition(it.EndPosition(), TextAffinity::kUpstream);
}

unsigned TextControlElement::selectionStart() const {
  if (!IsTextControl())
    return 0;
  if (ShouldApplySelectionCache())
    return cached_selection_start_;

  ComputedSelection computed_selection;
  ComputeSelection(kStart, computed_selection);
  return computed_selection.start;
}

void TextControlElement::ComputeSelection(
    uint32_t flags,
    ComputedSelection& computed_selection) const {
  DCHECK(IsTextControl());
#if DCHECK_IS_ON()
  // This code does not set all values of `computed_selection`. Ensure they
  // are set to the default.
  DCHECK_EQ(0u, computed_selection.start);
  DCHECK_EQ(0u, computed_selection.end);
  DCHECK_EQ(kSelectionHasNoDirection, computed_selection.direction);
#endif
  LocalFrame* frame = GetDocument().GetFrame();
  if (!frame)
    return;

  // To avoid regression on speedometer benchmark[1] test, we should not
  // update layout tree in this code block.
  // [1] http://browserbench.org/Speedometer/
  DocumentLifecycle::DisallowTransitionScope disallow_transition(
      GetDocument().Lifecycle());
  const SelectionInDomTree& selection =
      frame->Selection().GetSelectionInDomTree();
  if (flags & kStart) {
    computed_selection.start = IndexForPosition(
        InnerEditorElement(), selection.ComputeStartPosition());
  }
  if (flags & kEnd) {
    if (flags & kStart && !selection.IsRange()) {
      computed_selection.end = computed_selection.start;
    } else {
      computed_selection.end = IndexForPosition(InnerEditorElement(),
                                                selection.ComputeEndPosition());
    }
  }
  if (flags & kDirection && frame->Selection().IsDirectional()) {
    computed_selection.direction = (selection.IsAnchorFirst())
                                       ? kSelectionHasForwardDirection
                                       : kSelectionHasBackwardDirection;
  }
}

unsigned TextControlElement::selectionEnd() const {
  if (!IsTextControl())
    return 0;
  if (ShouldApplySelectionCache())
    return cached_selection_end_;
  ComputedSelection computed_selection;
  ComputeSelection(kEnd, computed_selection);
  return computed_selection.end;
}

static const AtomicString& DirectionString(
    TextFieldSelectionDirection direction) {
  static const base::NoDestructor<AtomicString> forward(
      AtomicString::FromLiteral<"forward">());
  static const base::NoDestructor<AtomicString> backward(
      AtomicString::FromLiteral<"backward">());

  switch (direction) {
    case kSelectionHasNoDirection:
      return keywords::kNone;
    case kSelectionHasForwardDirection:
      return *forward;
    case kSelectionHasBackwardDirection:
      return *backward;
  }

  NOTREACHED();
}

const AtomicString& TextControlElement::selectionDirection() const {
  // Ensured by HTMLInputElement::selectionDirectionForBinding().
  DCHECK(IsTextControl());
  if (ShouldApplySelectionCache())
    return DirectionString(cached_selection_direction_);
  ComputedSelection computed_selection;
  ComputeSelection(kDirection, computed_selection);
  return DirectionString(computed_selection.direction);
}

static inline void SetContainerAndOffsetForRange(Node* node,
                                                 int offset,
                                                 Node*& container_node,
                                                 int& offset_in_container) {
  if (node->IsTextNode()) {
    container_node = node;
    offset_in_container = offset;
  } else {
    container_node = node->parentNode();
    offset_in_container = node->NodeIndex() + offset;
  }
}

SelectionInDomTree TextControlElement::Selection() const {
  if (!GetLayoutObject() || !IsTextControl())
    return SelectionInDomTree();

  int start = cached_selection_start_;
  int end = cached_selection_end_;

  DCHECK_LE(start, end);
  HTMLElement* inner_text = InnerEditorElement();
  if (!inner_text)
    return SelectionInDomTree();

  if (!inner_text->HasChildren()) {
    return SelectionInDomTree::Builder()
        .Collapse(Position(inner_text, 0))
        .Build();
  }

  int offset = 0;
  Node* start_node = nullptr;
  Node* end_node = nullptr;
  for (Node& node : NodeTraversal::DescendantsOf(*inner_text)) {
    DCHECK(!node.hasChildren());
    DCHECK(node.IsTextNode() || IsA<HTMLBRElement>(node));
    int length = node.IsTextNode() ? Position::LastOffsetInNode(node) : 1;

    if (offset <= start && start <= offset + length)
      SetContainerAndOffsetForRange(&node, start - offset, start_node, start);

    if (offset <= end && end <= offset + length) {
      SetContainerAndOffsetForRange(&node, end - offset, end_node, end);
      break;
    }

    offset += length;
  }

  if (!start_node || !end_node)
    return SelectionInDomTree();

  TextAffinity affinity = TextAffinity::kDownstream;
  if (GetDocument().FocusedElement() == this && GetDocument().GetFrame()) {
    const SelectionInDomTree& selection =
        GetDocument().GetFrame()->Selection().GetSelectionInDomTree();
    affinity = selection.Affinity();
  }

  return SelectionInDomTree::Builder()
      .SetBaseAndExtent(Position(start_node, start), Position(end_node, end))
      .SetAffinity(affinity)
      .Build();
}

int TextControlElement::maxLength() const {
  int value;
  if (!ParseHTMLInteger(FastGetAttribute(html_names::kMaxlengthAttr), value))
    return -1;
  return value >= 0 ? value : -1;
}

int TextControlElement::minLength() const {
  int value;
  if (!ParseHTMLInteger(FastGetAttribute(html_names::kMinlengthAttr), value))
    return -1;
  return value >= 0 ? value : -1;
}

void TextControlElement::setMaxLength(int new_value,
                                      ExceptionState& exception_state) {
  int min = minLength();
  if (new_value < 0) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        Format("The value provided ({}) is not positive or 0.", new_value));
  } else if (min >= 0 && new_value < min) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        ExceptionMessages::IndexExceedsMinimumBound("maxLength", new_value,
                                                    min));
  } else {
    SetIntegralAttribute(html_names::kMaxlengthAttr, new_value);
  }
}

void TextControlElement::setMinLength(int new_value,
                                      ExceptionState& exception_state) {
  int max = maxLength();
  if (new_value < 0) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        Format("The value provided ({}) is not positive or 0.", new_value));
  } else if (max >= 0 && new_value > max) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        ExceptionMessages::IndexExceedsMaximumBound("minLength", new_value,
                                                    max));
  } else {
    SetIntegralAttribute(html_names::kMinlengthAttr, new_value);
  }
}

void TextControlElement::RestoreCachedSelection() {
  if (SetSelectionRange(cached_selection_start_, cached_selection_end_,
                        cached_selection_direction_))
    ScheduleSelectEvent();
}

void TextControlElement::SelectionChanged(bool user_triggered) {
  if (!GetLayoutObject() || !IsTextControl())
    return;

  // The cached selection is authoritative when ShouldApplySelectionCache() is
  // true, so only refresh it from the live DOM selection otherwise.
  if (!ShouldApplySelectionCache() ||
      !RuntimeEnabledFeatures::PreserveUnfocusedSelectionCacheEnabled()) {
    ComputedSelection computed_selection;
    ComputeSelection(kStart | kEnd | kDirection, computed_selection);
    CacheSelection(computed_selection.start, computed_selection.end,
                   computed_selection.direction);
  }

  LocalFrame* frame = GetDocument().GetFrame();
  if (!frame || !user_triggered)
    return;
  const SelectionInDomTree& selection =
      frame->Selection().GetSelectionInDomTree();
  if (!selection.IsRange())
    return;
  DispatchEvent(*Event::CreateBubble(event_type_names::kSelect));
}

void TextControlElement::ScheduleSelectEvent() {
  Event* event = Event::CreateBubble(event_type_names::kSelect);
  event->SetTarget(this);
  GetDocument().EnqueueAnimationFrameEvent(event);
}

void TextControlElement::ScheduleSelectionchangeEventOnThisOrDocument() {
  if (RuntimeEnabledFeatures::DispatchSelectionchangeEventPerElementEnabled()) {
    if (!IsInShadowTree()) {
      ScheduleSelectionchangeEvent();
    } else {
      GetDocument().ScheduleSelectionchangeEvent();
    }
  }
}

void TextControlElement::ParseAttribute(
    const AttributeModificationParams& params) {
  if (params.name == html_names::kPlaceholderAttr) {
    UpdatePlaceholderText();
    UpdatePlaceholderVisibility();
    UseCounter::Count(GetDocument(), WebFeature::kPlaceholderAttribute);
  } else if (params.name == html_names::kDirnameAttr) {
    if (!params.new_value.empty() && SupportsDirname()) {
      UseCounter::CountWebDXFeature(GetDocument(), WebDXFeature::kDirname);
    }
  } else if (params.name == html_names::kReadonlyAttr ||
             params.name == html_names::kDisabledAttr) {
    DisabledOrReadonlyAttributeChanged(params.name);
    HTMLFormControlElementWithState::ParseAttribute(params);
    if (params.new_value.IsNull())
      return;

    if (HTMLElement* inner_editor = InnerEditorElement()) {
      if (auto* frame = GetDocument().GetFrame())
        frame->GetSpellChecker().RemoveSpellingAndGrammarMarkers(*inner_editor);
    }
  } else if (params.name == html_names::kSpellcheckAttr) {
    if (HTMLElement* inner_editor = InnerEditorElement()) {
      if (auto* frame = GetDocument().GetFrame()) {
        frame->GetSpellChecker().RespondToChangedEnablement(
            *inner_editor, IsSpellCheckingEnabled());
      }
    }
  } else {
    HTMLFormControlElementWithState::ParseAttribute(params);
  }
}

void TextControlElement::DisabledOrReadonlyAttributeChanged(
    const QualifiedName& attr) {
  if (Element* inner_editor = InnerEditorElement()) {
    inner_editor->SetNeedsStyleRecalc(
        kLocalStyleChange, StyleChangeReasonForTracing::FromAttribute(attr));
  }
}

bool TextControlElement::LastChangeWasUserEdit() const {
  if (!IsTextControl())
    return false;
  return last_change_was_user_edit_;
}

std::pair<Text*, unsigned> TextControlElement::ResolveValueOffset(
    unsigned target) const {
  Element* inner = InnerEditorElement();
  if (!inner) {
    return {nullptr, 0};
  }

  unsigned offset = 0;
  Text* last_text = nullptr;
  for (Node* n = inner->firstChild(); n; n = n->nextSibling()) {
    if (auto* text = DynamicTo<Text>(n)) {
      unsigned node_end = offset + text->data().length();
      if (target <= node_end) {
        return {text, target - offset};
      }
      last_text = text;
      offset = node_end;
    } else if (IsA<HTMLBRElement>(n) &&
               !TextControlElement::IsPlaceholderBreakElement(n)) {
      if (last_text && target <= offset) {
        return {last_text, last_text->data().length()};
      }
      // A hard line break serializes to a single "\n" code unit in the value
      // string, so it advances the offset by one.
      ++offset;
    }
  }
  if (last_text) {
    return {last_text, last_text->data().length()};
  }
  return {nullptr, 0};
}

HTMLBRElement* TextControlElement::CreatePlaceholderBreakElement() const {
  auto* element = MakeGarbageCollected<HTMLBRElement>(GetDocument());
  element->setAttribute(html_names::kIdAttr,
                        shadow_element_names::kIdPlaceholderBreak);
  return element;
}

bool TextControlElement::IsPlaceholderBreakElement(const Node* node) {
  return IsA<HTMLBRElement>(node) &&
         To<Element>(node)->GetIdAttribute() ==
             shadow_element_names::kIdPlaceholderBreak;
}

void TextControlElement::UpdatePlaceholderBreakAriaHidden(const String& value) {
  if (!RuntimeEnabledFeatures::
          TextAreaPlaceholderBreakAriaHiddenUpdateEnabled() ||
      !IsA<HTMLTextAreaElement>(this)) {
    return;
  }
  Node* last_child = InnerEditorElement()->lastChild();
  if (!IsPlaceholderBreakElement(last_child)) {
    return;
  }
  // The same placeholder break can be kept while the value changes, e.g. when
  // text is pasted into an empty <textarea>. So the attribute is updated here
  // rather than when the element is created.
  // If the value ends with a newline, the placeholder break represents the
  // blank last line, and should be exposed to accessibility. Otherwise, e.g.
  // for an empty value, it only provides one line-height and should be hidden.
  auto& placeholder_break = To<Element>(*last_child);
  const bool should_hide = !value.ends_with('\n');
  if (should_hide ==
      placeholder_break.FastHasAttribute(html_names::kAriaHiddenAttr)) {
    return;
  }
  if (should_hide) {
    placeholder_break.setAttribute(html_names::kAriaHiddenAttr,
                                   keywords::kTrue);
  } else {
    placeholder_break.removeAttribute(html_names::kAriaHiddenAttr);
  }
}

void TextControlElement::AdjustPlaceholderBreakElement() {
  HTMLElement* inner_editor = InnerEditorElement();
  if (inner_editor->GetLayoutObject() &&
      inner_editor->GetLayoutObject()->Style().ShouldCollapseBreaks()) {
    return;
  }
  Node* last_child = inner_editor->lastChild();

  // Remove the last empty text.  It prevents from adding the placeholder
  // break though it produces no height.
  while (auto* text_last_child = DynamicTo<Text>(last_child)) {
    if (!text_last_child->data().empty()) {
      break;
    }
    last_child = last_child->previousSibling();
    text_last_child->remove();
  }

  if (IsA<HTMLBRElement>(last_child)) {
    if (!IsPlaceholderBreakElement(last_child)) {
      inner_editor->AppendChild(CreatePlaceholderBreakElement());
    } else if (IsPlaceholderBreakElement(last_child->previousSibling())) {
      // Some editing commands removes the placeholder break, and this removal
      // operation is recorded to UndoStack. If an undo is executed, the
      // placeholder break is added back even if another placeholder break
      // exists.
      last_child->remove();
    }
    return;
  }
  if (!last_child && IsA<HTMLTextAreaElement>(this)) {
    // We need a placeholder break for an empty value in order to provide one
    // line-height and a baseline even if this element is not editable.
    auto* placeholder_break = CreatePlaceholderBreakElement();
    placeholder_break->setAttribute(html_names::kAriaHiddenAttr,
                                    keywords::kTrue);
    inner_editor->AppendChild(placeholder_break);
    return;
  }
  auto* last_child_text_node = DynamicTo<Text>(last_child);
  if (!last_child_text_node)
    return;
  if (last_child_text_node->data().ends_with('\n') ||
      last_child_text_node->data().ends_with('\r')) {
    inner_editor->AppendChild(CreatePlaceholderBreakElement());
  }
}

void TextControlElement::SetInnerEditorValue(const String& value) {
  DCHECK(!OpenShadowRoot());
  if (!IsTextControl() || OpenShadowRoot())
    return;

  bool text_is_changed = value != SerializeInnerEditorValue();
  HTMLElement* inner_editor = EnsureInnerEditorElement();
  if (!text_is_changed && inner_editor->HasChildren())
    return;

  // If the last child is a trailing <br> that's appended below, remove it
  // first so as to enable setInnerText() fast path of updating a text node.
  if (IsPlaceholderBreakElement(inner_editor->lastChild())) {
    inner_editor->RemoveChild(inner_editor->lastChild(), ASSERT_NO_EXCEPTION);
  }

  // We don't use setTextContent.  It triggers unnecessary paint.
  if (value.empty()) {
    inner_editor->RemoveChildren();
  } else if (IsA<HTMLInputElement>(this)) {
    inner_editor->RemoveChildren();
    AppendText(value, 0, value.length(), *inner_editor);
  } else {
    inner_editor->RemoveChildren();
    // For <textarea>, \n is replaced with <br>.
    AppendTextOrBr(value, *inner_editor);
  }

  // Add a placeholder <br> so that we can put the caret at the next line of
  // the last newline.
  AdjustPlaceholderBreakElement();
  UpdatePlaceholderBreakAriaHidden(value);

  if (text_is_changed) {
    MaybeSetHasBeenHeuristicCustomPasswordJS();
    UpdatePasswordTracking();

    if (GetLayoutObject()) {
      if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
        cache->HandleTextFormControlChanged(this);
      }
    }
  }
}

void TextControlElement::AppendTextOrBr(const String& value,
                                        ContainerNode& container) {
  Document& doc = container.GetDocument();
  wtf_size_t start = 0;
  while (start < value.length()) {
    wtf_size_t i = value.find('\n', start);
    if (i == kNotFound) {
      AppendText(value, start, value.length(), container);
      break;
    }
    if (start != i) {
      // Append [start, i).
      AppendText(value, start, i, container);
    }
    // Append a BR.
    container.AppendChild(MakeGarbageCollected<HTMLBRElement>(doc));
    start = i + 1;
  }
}

String TextControlElement::SerializeInnerEditorValue() const {
  DCHECK(!OpenShadowRoot());
  HTMLElement* inner_editor = InnerEditorElement();
  if (!inner_editor || !IsTextControl())
    return g_empty_string;

  // Typically, innerEditor has 0 or one Text node followed by 0 or one <br>.
  if (!inner_editor->HasChildren())
    return g_empty_string;
  Node& first_child = *inner_editor->firstChild();
  if (auto* first_child_text_node = DynamicTo<Text>(first_child)) {
    Node* second_child = first_child.nextSibling();
    if (!second_child || (!second_child->nextSibling() &&
                          IsPlaceholderBreakElement(second_child))) {
      return first_child_text_node->data();
    }
  } else if (!first_child.nextSibling() &&
             IsPlaceholderBreakElement(&first_child)) {
    return g_empty_string;
  }

  auto [length, is_8bit] = AnalyzeInnerEditorValue(nullptr);
  return SerializeInnerEditorValueInternal(length, is_8bit);
}

std::pair<wtf_size_t, bool> TextControlElement::AnalyzeInnerEditorValue(
    HeapHashMap<Member<const Text>, unsigned>* offset_map) const {
  const HTMLElement* inner_editor = InnerEditorElement();
  if (!inner_editor) {
    return {0u, true};
  }
  wtf_size_t offset = 0;
  bool is_8bit = true;
  for (const auto& child : NodeTraversal::ChildrenOf(*inner_editor)) {
    if (const auto* text = DynamicTo<Text>(child)) {
      if (offset_map) {
        offset_map->insert(text, offset);
      }
      offset += text->length();
      is_8bit = is_8bit && text->data().Is8Bit();
    } else if (!TextControlElement::IsPlaceholderBreakElement(&child)) {
      DCHECK(IsA<HTMLBRElement>(child));
      ++offset;
    }
  }
  return {offset, is_8bit};
}

String TextControlElement::SerializeInnerEditorValueInternal(
    wtf_size_t length,
    bool is_8bit) const {
  if (length == 0u) {
    return g_empty_string;
  }
  const HTMLElement* inner_editor = InnerEditorElement();
  const auto* first_text = DynamicTo<Text>(inner_editor->firstChild());
  if (first_text && !first_text->nextSibling()) {
    return first_text->data();
  }
  if (is_8bit) {
    StringBuffer<LChar> buffer(length);
    base::span<LChar> span = buffer.Span();
    for (const auto& child : NodeTraversal::ChildrenOf(*inner_editor)) {
      if (const auto* text = DynamicTo<Text>(child)) {
        span.take_first(text->data().length()).copy_from(text->data().Span8());
      } else if (!IsPlaceholderBreakElement(&child)) {
        DCHECK(IsA<HTMLBRElement>(child));
        span[0] = uchar::kLineFeed;
        span = span.subspan(1u);
      }
    }
    return buffer.Release();
  }
  StringBuffer<UChar> buffer(length);
  base::span<UChar> span = buffer.Span();
  for (const auto& child : NodeTraversal::ChildrenOf(*inner_editor)) {
    if (const auto* text = DynamicTo<Text>(child)) {
      base::span<UChar> destination = span.take_first(text->data().length());
      if (text->data().Is8Bit()) {
        std::ranges::copy(text->data().Span8(), destination.begin());
      } else {
        destination.copy_from(text->data().Span16());
      }
    } else if (!IsPlaceholderBreakElement(&child)) {
      DCHECK(IsA<HTMLBRElement>(child));
      span[0] = uchar::kLineFeed;
      span = span.subspan(1u);
    }
  }
  return buffer.Release();
}

String TextControlElement::InnerEditorValue() const {
  return SerializeInnerEditorValue();
}

String TextControlElement::ValueWithHardLineBreaks() const {
  // FIXME: It's not acceptable to ignore the HardWrap setting when there is no
  // layoutObject.  While we have no evidence this has ever been a practical
  // problem, it would be best to fix it some day.
  HTMLElement* inner_text = InnerEditorElement();
  if (!inner_text || !IsTextControl())
    return Value();

  auto* layout_object = To<LayoutBlockFlow>(inner_text->GetLayoutObject());
  if (!layout_object)
    return Value();

  StringBuilder result;
  bool has_valid_ifcs = false;
  for (auto* anonymous = To<LayoutBlockFlow>(layout_object->FirstChild());
       anonymous; anonymous = To<LayoutBlockFlow>(anonymous->NextSibling())) {
    InlineCursor cursor(*anonymous);
    if (!cursor) {
      continue;
    }
    const auto* mapping = InlineNode::GetOffsetMapping(anonymous);
    if (!mapping) {
      continue;
    }
    has_valid_ifcs = true;
    Position break_position = GetNextSoftBreak(*mapping, cursor);
    const Node* node =
        anonymous->FirstChild() ? anonymous->FirstChild()->GetNode() : nullptr;
    for (; node && node->GetLayoutObject() &&
           node->GetLayoutObject()->Parent() == anonymous;
         node = node->nextSibling()) {
      AppendWrappedNode(*inner_text, *node, *mapping, cursor, break_position,
                        result);
    }
  }
  return has_valid_ifcs ? result.ReleaseString() : Value();
}

TextControlElement* EnclosingTextControl(const Position& position) {
  DCHECK(position.IsNull() || position.IsOffsetInAnchor() ||
         position.ComputeContainerNode() ||
         !position.AnchorNode()->OwnerShadowHost() ||
         (position.AnchorNode()->parentNode() &&
          position.AnchorNode()->parentNode()->IsShadowRoot()));
  return EnclosingTextControl(position.ComputeContainerNode());
}

TextControlElement* EnclosingTextControl(const PositionInFlatTree& position) {
  Node* container = position.ComputeContainerNode();
  if (IsTextControl(container)) {
    // For example, #inner-editor@beforeAnchor reaches here.
    return ToTextControl(container);
  }
  return EnclosingTextControl(container);
}

TextControlElement* EnclosingTextControl(const Node* container) {
  if (!container)
    return nullptr;
  Element* ancestor = container->OwnerShadowHost();
  return ancestor && IsTextControl(*ancestor) &&
                 container->ContainingShadowRoot()->IsUserAgent()
             ? ToTextControl(ancestor)
             : nullptr;
}

bool IsInTextControlInnerEditor(const Node& node) {
  const TextControlElement* text_control = EnclosingTextControl(&node);
  if (!text_control) {
    return false;
  }
  const Element* inner_editor = text_control->InnerEditorElement();
  return inner_editor &&
         (&node == inner_editor || node.IsDescendantOf(inner_editor));
}

String TextControlElement::DirectionForFormData() const {
  for (const HTMLElement* element = this; element;
       element = Traversal<HTMLElement>::FirstAncestor(*element)) {
    const AtomicString& dir_attribute_value =
        element->FastGetAttribute(html_names::kDirAttr);
    if (dir_attribute_value.IsNull()) {
      auto* input_element = DynamicTo<HTMLInputElement>(*this);
      if (input_element && input_element->IsTelephone()) {
        break;
      }
      continue;
    }

    if (EqualIgnoringAsciiCase(dir_attribute_value, "rtl") ||
        EqualIgnoringAsciiCase(dir_attribute_value, "ltr")) {
      return dir_attribute_value;
    }

    if (EqualIgnoringAsciiCase(dir_attribute_value, "auto")) {
      return element->CachedDirectionality() == TextDirection::kRtl ? "rtl"
                                                                    : "ltr";
    }
  }

  return "ltr";
}

void TextControlElement::AppendDirnameToFormData(FormData& form_data) const {
  if (!SupportsDirname()) {
    return;
  }
  const AtomicString& dirname_attr_value =
      FastGetAttribute(html_names::kDirnameAttr);
  if (!dirname_attr_value.IsNull()) {
    form_data.AppendFromElement(dirname_attr_value, DirectionForFormData());
  }
}

void TextControlElement::SetAutofillValue(
    const String& value,
    WebAutofillState autofill_state,
    IsSensitiveAutofillValue is_sensitive) {
  const String truncated_value = value.substr(0, maxLength());
  // Set before `SetValue()` so synchronous `input`/`change` handlers (e.g.,
  // `cloneNode()`) observe the sensitive state while the value is populated.
  SetSensitiveValueFilled(is_sensitive && !truncated_value.empty());
  // Set the value trimmed to the max length of the field and dispatch the input
  // and change events.
  SetValue(truncated_value,
           TextFieldEventBehavior::kDispatchInputAndChangeEvent,
           TextControlSetValueSelection::kSetSelectionToEnd,
           value.empty() ? WebAutofillState::kNotFilled : autofill_state);
  // Re-assert after `SetValue()` so clear-and-reformat event handlers cannot
  // drop `sensitive_value_filled_`, while handlers or sanitization leaving the
  // control empty clear it.
  SetSensitiveValueFilled(is_sensitive && !Value().empty());
}

void TextControlElement::DidUpdateValue() {
  if (SensitiveValueFilled() && Value().empty()) {
    SetSensitiveValueFilled(false);
  }
}

void TextControlElement::SetAutofillState(WebAutofillState autofill_state) {
  if (autofill_state == WebAutofillState::kNotFilled &&
      !SuggestedValue().empty()) {
    SetSuggestedValue(String());
  }
  HTMLFormControlElementWithState::SetAutofillState(autofill_state);
}

void TextControlElement::SetSuggestedValue(const String& value) {
  // Avoid calling maxLength() if possible as it's non-trivial.
  const String new_suggested_value =
      value.empty() ? value : value.substr(0, maxLength());
  if (new_suggested_value == suggested_value_) {
    return;
  }
  suggested_value_ = new_suggested_value;

  // A null value indicates that the inner editor value should be shown, and a
  // non-null one indicates it should be hidden so that the suggested value can
  // be shown.
  if (auto* editor = InnerEditorElement()) {
    if (!new_suggested_value.IsNull() && !InnerEditorValue().empty()) {
      editor->SetVisibility(false);
    } else if (new_suggested_value.IsNull()) {
      editor->SetVisibility(true);
    }
  }

  HTMLElement* placeholder = UpdatePlaceholderText();
  if (!placeholder)
    return;

  UpdatePlaceholderVisibility();
  UpdatePlaceholderShadowPseudoId(*placeholder);
}

HTMLElement* TextControlElement::CreateInnerEditorElement() {
  DCHECK(!inner_editor_);
  inner_editor_ =
      MakeGarbageCollected<TextControlInnerEditorElement>(GetDocument());
  return inner_editor_.Get();
}

const String& TextControlElement::SuggestedValue() const {
  return suggested_value_;
}

void TextControlElement::ScheduleSelectionchangeEvent() {
  if (RuntimeEnabledFeatures::CoalesceSelectionchangeEventEnabled()) {
    if (has_scheduled_selectionchange_event_)
      return;
    has_scheduled_selectionchange_event_ = true;
    EnqueueEvent(*Event::CreateBubble(event_type_names::kSelectionchange),
                 TaskType::kMiscPlatformAPI);
  } else {
    EnqueueEvent(*Event::CreateBubble(event_type_names::kSelectionchange),
                 TaskType::kMiscPlatformAPI);
  }
}

void TextControlElement::OpaqueRangeData::Trace(Visitor* visitor) const {
  visitor->Trace(ranges);
}

void TextControlElement::Trace(Visitor* visitor) const {
  visitor->Trace(inner_editor_);
  visitor->Trace(opaque_range_data_);
  HTMLFormControlElementWithState::Trace(visitor);
}

void TextControlElement::CloneNonAttributePropertiesFrom(
    const Element& source,
    NodeCloningData& data) {
  const TextControlElement& source_element =
      static_cast<const TextControlElement&>(source);
  last_change_was_user_edit_ = source_element.last_change_was_user_edit_;
  interacted_state_ = source_element.interacted_state_;
  if (source_element.has_been_heuristic_custom_password_js_) {
    has_been_heuristic_custom_password_js_ = true;
    UpdatePasswordTracking();
  }
  HTMLFormControlElementWithState::CloneNonAttributePropertiesFrom(source,
                                                                   data);
}

TextOverflowData TextControlElement::ValueForTextOverflow() const {
  if (GetDocument().FocusedElement() == this) {
    return TextOverflowData(TextOverflowData::Type::kClip);
  }
  return ComputedStyleRef().TextOverflow();
}

void TextControlElement::DisconnectAllOpaqueRanges() {
  while (HasOpaqueRanges()) {
    opaque_range_data_->ranges.back()->disconnect();
  }
}

void TextControlElement::RemovedFrom(ContainerNode& insertion_point) {
  if (insertion_point.isConnected() &&
      RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext())) {
    DisconnectAllOpaqueRanges();
  }
  HTMLFormControlElementWithState::RemovedFrom(insertion_point);
}

void TextControlElement::RegisterOpaqueRange(OpaqueRange* range) {
  if (!opaque_range_data_) {
    opaque_range_data_ = MakeGarbageCollected<OpaqueRangeData>();
  }
  opaque_range_data_->ranges.push_back(range);
}

void TextControlElement::UnregisterOpaqueRange(OpaqueRange* range) {
  if (!opaque_range_data_) {
    return;
  }
  auto& ranges = opaque_range_data_->ranges;
  auto iter = std::ranges::find(ranges, range);
  if (iter != ranges.end()) {
    ranges.erase(iter);
  }
}

OpaqueRange* TextControlElement::createValueRange(
    unsigned start_offset,
    unsigned end_offset,
    ExceptionState& exception_state) {
  CHECK(RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()));

  const String value = Value();
  if (start_offset > value.length() || end_offset > value.length()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        "Start or end offset exceeds value length.");
    return nullptr;
  }

  // Auto-collapse backwards ranges to match Range behavior.
  if (start_offset > end_offset) {
    end_offset = start_offset;
  }

  return OpaqueRange::Create(GetDocument(), this, start_offset, end_offset);
}

void TextControlElement::NotifyOpaqueRangesOfTextChange(
    unsigned change_offset,
    unsigned deleted_count,
    unsigned inserted_count) const {
  DCHECK(RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()));
  if (!HasOpaqueRanges()) {
    return;
  }
  for (const auto& range : opaque_range_data_->ranges) {
    range->UpdateOffsetsForTextChange(change_offset, deleted_count,
                                      inserted_count);
  }
}

void TextControlElement::CaptureOpaqueRangePreEdit() {
  DCHECK(RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()));
  if (!HasOpaqueRanges()) {
    return;
  }
  const String old_value = InnerEditorValue();
  const unsigned old_length = old_value.length();
  opaque_range_data_->pending_user_edit.emplace(
      PendingUserEditSnapshot{old_value, std::min(selectionStart(), old_length),
                              std::min(selectionEnd(), old_length)});
}

void TextControlElement::CommitOpaqueRangeEdit() {
  DCHECK(RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()));
  if (!opaque_range_data_) {
    // No range was ever registered, so there is no pending edit to reset.
    return;
  }
  auto& pending_user_edit = opaque_range_data_->pending_user_edit;
  if (opaque_range_data_->ranges.empty() || !pending_user_edit) {
    pending_user_edit.reset();
    return;
  }

  // After observable value mutation and before 'input' listeners, compute and
  // apply a selection-bounded single replace using the pre-edit baseline.
  ApplyOpaqueRangeUpdate(pending_user_edit->old_value,
                         pending_user_edit->selection_start,
                         pending_user_edit->selection_end);
  pending_user_edit.reset();
}

void TextControlElement::ApplyOpaqueRangeUpdate(const String& old_value,
                                                unsigned sel_start,
                                                unsigned sel_end) {
  const String new_value = InnerEditorValue();
  if (old_value == new_value) {
    return;
  }

  const unsigned old_length = old_value.length();
  const unsigned new_length = new_value.length();

  // Clamp selection to valid range.
  unsigned selection_start = std::min(sel_start, old_length);
  unsigned selection_end = std::min(sel_end, old_length);
  if (selection_start > selection_end) {
    std::swap(selection_start, selection_end);
  }

  // Longest common prefix that can't advance past the original selection start.
  unsigned prefix = 0;
  while (prefix < old_length && prefix < new_length &&
         old_value[prefix] == new_value[prefix]) {
    ++prefix;
  }
  prefix = std::min(prefix, selection_start);

  // Longest common suffix that avoids overlapping the prefix and doesn't extend
  // beyond the original selection end.
  const unsigned max_old_suffix = old_length - prefix;
  const unsigned max_new_suffix = new_length - prefix;
  // Maximum suffix length bounded by the original selection end.
  const unsigned maximum_suffix_length = old_length - selection_end;
  const unsigned suffix_limit =
      std::min(max_old_suffix, std::min(max_new_suffix, maximum_suffix_length));

  unsigned suffix = 0;
  while (suffix < suffix_limit && old_value[old_length - 1 - suffix] ==
                                      new_value[new_length - 1 - suffix]) {
    ++suffix;
  }

  // Compute net change as a delete + insert at the prefix.
  const unsigned deleted_count = old_length - prefix - suffix;
  const unsigned inserted_count = new_length - prefix - suffix;
  if (deleted_count || inserted_count) {
    NotifyOpaqueRangesOfTextChange(prefix, deleted_count, inserted_count);
  }
}

void TextControlElement::CommitProgrammaticOpaqueRangeEdit(
    const String& old_value,
    unsigned old_sel_start,
    unsigned old_sel_end) {
  if (!RuntimeEnabledFeatures::OpaqueRangeEnabled(GetExecutionContext()) ||
      !HasOpaqueRanges()) {
    return;
  }
  // Clear any pending user pre-edit snapshot to avoid applying a user-driven
  // diff after a programmatic value change.
  opaque_range_data_->pending_user_edit.reset();

  ApplyOpaqueRangeUpdate(old_value, old_sel_start, old_sel_end);
}

void TextControlElement::SetSkipNextSetValueAutoDiff(bool should_skip) {
  skip_next_set_value_auto_diff_ = should_skip;
}

bool TextControlElement::ShouldSkipNextSetValueAutoDiff() const {
  return skip_next_set_value_auto_diff_;
}

bool TextControlElement::ShouldTrackPassword() const {
  // Don't track the password field for redaction if it's empty.
  return HTMLFormControlElementWithState::ShouldTrackPassword() &&
         !Value().empty();
}

bool TextControlElement::IsNativeOrHeuristicPassword() const {
  return HTMLFormControlElementWithState::IsNativeOrHeuristicPassword() ||
         HasBeenHeuristicCustomPasswordJS();
}

void TextControlElement::MaybeSetHasBeenHeuristicCustomPasswordJS() {
  bool new_value = IsTextControl() && (has_been_heuristic_custom_password_js_ ||
                                       IsLikelyJSCustomPasswordField(Value()));
  if (new_value == has_been_heuristic_custom_password_js_) {
    return;
  }

  has_been_heuristic_custom_password_js_ = new_value;
  UpdatePasswordTracking();
}

}  // namespace blink
