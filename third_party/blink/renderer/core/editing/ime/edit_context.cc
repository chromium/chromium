// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/ime/edit_context.h"

#include <algorithm>
#include <vector>

#include "base/auto_reset.h"
#include "base/numerics/safe_conversions.h"
#include "base/trace_event/trace_event.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_range.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_edit_context_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_underline_style.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_underline_thickness.h"
#include "third_party/blink/renderer/core/css/css_color.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/ime/character_bounds_update_event.h"
#include "third_party/blink/renderer/core/editing/ime/ime_code_point_utils.h"
#include "third_party/blink/renderer/core/editing/ime/input_method_controller.h"
#include "third_party/blink/renderer/core/editing/ime/text_format.h"
#include "third_party/blink/renderer/core/editing/ime/text_format_update_event.h"
#include "third_party/blink/renderer/core/editing/ime/text_update_event.h"
#include "third_party/blink/renderer/core/editing/state_machines/backward_grapheme_boundary_state_machine.h"
#include "third_party/blink/renderer/core/editing/state_machines/forward_grapheme_boundary_state_machine.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/events/composition_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/text/text_boundaries.h"
#include "third_party/blink/renderer/platform/wtf/decimal.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "ui/base/ime/ime_text_span.h"
#include "ui/gfx/geometry/rect_conversions.h"

namespace blink {

EditContext::EditContext(ScriptState* script_state, const EditContextInit* dict)
    : ActiveScriptWrappable<EditContext>({}),
      execution_context_(ExecutionContext::From(script_state)) {
  DCHECK(IsMainThread());
  UseCounter::Count(GetExecutionContext(), WebFeature::kEditContext);

  if (dict->hasText())
    text_ = dict->text();

  if (dict->hasSelectionStart())
    selection_start_ = std::min(dict->selectionStart(), text_.length());

  if (dict->hasSelectionEnd())
    selection_end_ = std::min(dict->selectionEnd(), text_.length());
}

EditContext* EditContext::Create(ScriptState* script_state,
                                 const EditContextInit* dict) {
  return MakeGarbageCollected<EditContext>(script_state, dict);
}

EditContext::~EditContext() = default;

const AtomicString& EditContext::InterfaceName() const {
  return event_target_names::kEditContext;
}

ExecutionContext* EditContext::GetExecutionContext() const {
  return execution_context_;
}

void EditContext::SetExecutionContext(ExecutionContext* context) {
  execution_context_ = context;
}

LocalDOMWindow* EditContext::DomWindow() const {
  return To<LocalDOMWindow>(GetExecutionContext());
}

bool EditContext::HasPendingActivity() const {
  return GetExecutionContext() && HasEventListeners();
}

InputMethodController& EditContext::GetInputMethodController() const {
  return DomWindow()->GetFrame()->GetInputMethodController();
}

bool EditContext::IsEditContextActive() const {
  return true;
}

ui::mojom::VirtualKeyboardVisibilityRequest
EditContext::GetLastVirtualKeyboardVisibilityRequest() const {
  return GetInputMethodController().GetLastVirtualKeyboardVisibilityRequest();
}

void EditContext::SetVirtualKeyboardVisibilityRequest(
    ui::mojom::VirtualKeyboardVisibilityRequest vk_visibility_request) {
  GetInputMethodController().SetVirtualKeyboardVisibilityRequest(
      vk_visibility_request);
}

void EditContext::DispatchCompositionEndEvent(const String& text) {
  auto* event = MakeGarbageCollected<CompositionEvent>(
      event_type_names::kCompositionend, DomWindow(), text);
  DispatchEvent(*event);
}

bool EditContext::DispatchCompositionStartEvent(const String& text) {
  auto* event = MakeGarbageCollected<CompositionEvent>(
      event_type_names::kCompositionstart, DomWindow(), text);
  DispatchEvent(*event);
  return DomWindow();
}

bool EditContext::DispatchBeforeInputEventForInsertion(const String& text) {
  if (text.empty() && selection_start_ == selection_end_) {
    return true;
  }

  Node* target = EventTargetNodeForDocument(DomWindow()->document());
  if (DispatchBeforeInputInsertText(target, text) !=
      DispatchEventResult::kNotCanceled) {
    return false;
  }

  // The 'beforeinput' event handler may have detached the frame or
  // deactivated this EditContext.
  if (!DomWindow() || !DomWindow()->GetFrame() ||
      GetInputMethodController().GetActiveEditContext() != this) {
    return false;
  }

  return true;
}

void EditContext::DispatchCharacterBoundsUpdateEvent(uint32_t range_start,
                                                     uint32_t range_end) {
  auto* event = MakeGarbageCollected<CharacterBoundsUpdateEvent>(
      event_type_names::kCharacterboundsupdate, range_start, range_end);
  DispatchEvent(*event);
}

void EditContext::DispatchTextUpdateEvent(const String& text,
                                          uint32_t update_range_start,
                                          uint32_t update_range_end,
                                          uint32_t new_selection_start,
                                          uint32_t new_selection_end) {
  TextUpdateEvent* event = MakeGarbageCollected<TextUpdateEvent>(
      event_type_names::kTextupdate, text, update_range_start, update_range_end,
      new_selection_start, new_selection_end);
  DispatchEvent(*event);
}

void EditContext::DispatchTextFormatEvent(
    const std::vector<ui::ImeTextSpan>& ime_text_spans) {
  // Loop through IME text spans to prepare an array of TextFormat and
  // fire textformateupdate event.
  DCHECK(has_composition_);
  HeapVector<Member<TextFormat>> text_formats;
  text_formats.reserve(base::checked_cast<wtf_size_t>(ime_text_spans.size()));

  for (const auto& ime_text_span : ime_text_spans) {
    const auto range_start = base::checked_cast<wtf_size_t>(
        ime_text_span.start_offset + composition_range_start_);
    const auto range_end = base::checked_cast<wtf_size_t>(
        ime_text_span.end_offset + composition_range_start_);

    V8UnderlineThickness::Enum underline_thickness;
    V8UnderlineStyle::Enum underline_style;

    switch (ime_text_span.thickness) {
      case ui::ImeTextSpan::Thickness::kNone:
        underline_thickness = V8UnderlineThickness::Enum::kNone;
        break;
      case ui::ImeTextSpan::Thickness::kThin:
        underline_thickness = V8UnderlineThickness::Enum::kThin;
        break;
      case ui::ImeTextSpan::Thickness::kThick:
        underline_thickness = V8UnderlineThickness::Enum::kThick;
        break;
    }
    switch (ime_text_span.underline_style) {
      case ui::ImeTextSpan::UnderlineStyle::kNone:
        underline_style = V8UnderlineStyle::Enum::kNone;
        break;
      case ui::ImeTextSpan::UnderlineStyle::kSolid:
        underline_style = V8UnderlineStyle::Enum::kSolid;
        break;
      case ui::ImeTextSpan::UnderlineStyle::kDot:
        underline_style = V8UnderlineStyle::Enum::kDotted;
        break;
      case ui::ImeTextSpan::UnderlineStyle::kDash:
        underline_style = V8UnderlineStyle::Enum::kDashed;
        break;
      case ui::ImeTextSpan::UnderlineStyle::kSquiggle:
        underline_style = V8UnderlineStyle::Enum::kWavy;
        break;
    }

    text_formats.push_back(TextFormat::Create(
        range_start, range_end, underline_style, underline_thickness));
  }

  TextFormatUpdateEvent* event = MakeGarbageCollected<TextFormatUpdateEvent>(
      event_type_names::kTextformatupdate, text_formats);
  DispatchEvent(*event);
}

void EditContext::Focus() {
  TRACE_EVENT0("ime", "EditContext::Focus");

  EditContext* current_active_edit_context =
      GetInputMethodController().GetActiveEditContext();
  if (current_active_edit_context && current_active_edit_context != this) {
    // Reset the state of the EditContext if there is
    // an active composition in progress.
    current_active_edit_context->FinishComposingText(
        ConfirmCompositionBehavior::kKeepSelection);
  }
  GetInputMethodController().SetActiveEditContext(this);
}

void EditContext::Blur() {
  TRACE_EVENT0("ime", "EditContext::Blur");

  if (GetInputMethodController().GetActiveEditContext() != this) {
    return;
  }
  // Clean up the state of the |this| EditContext.
  FinishComposingText(ConfirmCompositionBehavior::kKeepSelection);
  GetInputMethodController().SetActiveEditContext(nullptr);
}

void EditContext::updateSelection(uint32_t start,
                                  uint32_t end,
                                  ExceptionState& exception_state) {
  TRACE_EVENT2("ime", "EditContext::updateSelection", "start", start, "end",
               end);

  uint32_t bound_start = std::min(start, text_.length());
  uint32_t bound_end = std::min(end, text_.length());
  if (bound_start != start || bound_end != end) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kEditContextUpdateSelectionRangeExceedsTextRange);
  }

  if (has_composition_ &&
      (bound_start != selection_start_ || bound_end != selection_end_)) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kEditContextUpdateSelectionDuringActiveComposition);

    if (RuntimeEnabledFeatures::
            EditContextHandleTextOrSelectionUpdateDuringCompositionEnabled()) {
      // Abort the composition.
      CancelComposition();
      // Re-adjust bounds after removing current composition text.
      bound_start = std::min(start, text_.length());
      bound_end = std::min(end, text_.length());
    }
  }

  SetSelection(bound_start, bound_end);
  if (!has_composition_)
    return;

  // There is an active composition so need to set the range of the
  // composition too so that we can commit the string properly.
  if (composition_range_start_ == 0 && composition_range_end_ == 0) {
    composition_range_start_ = OrderedSelectionStart();
    composition_range_end_ = OrderedSelectionEnd();
  }
}

void EditContext::updateCharacterBounds(
    uint32_t range_start,
    const HeapVector<Member<DOMRect>>& character_bounds) {
  character_bounds_range_start_ = range_start;

  TRACE_EVENT2("ime", "EditContext::updateCharacterBounds", "range_start",
               range_start, "size", character_bounds.size());

  if (range_start > text_.length() ||
      character_bounds.size() > text_.length() - range_start) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kEditContextUpdateCharacterBoundsExceedsTextRange);
  }

  character_bounds_.clear();
  std::ranges::for_each(character_bounds, [this](const auto& bounds) {
    auto result_bounds = gfx::ToEnclosingRect(
        gfx::RectF(ClampToWithNaNTo0<float>(bounds->x()),
                   ClampToWithNaNTo0<float>(bounds->y()),
                   ClampToWithNaNTo0<float>(bounds->width()),
                   ClampToWithNaNTo0<float>(bounds->height())));
    TRACE_EVENT1("ime", "EditContext::updateCharacterBounds", "charBounds",
                 result_bounds.ToString());
    character_bounds_.push_back(result_bounds);
  });
}

void EditContext::updateControlBounds(DOMRect* control_bounds) {
  const gfx::Rect new_control_bounds = gfx::ToEnclosingRect(
      gfx::RectF(ClampToWithNaNTo0<float>(control_bounds->x()),
                 ClampToWithNaNTo0<float>(control_bounds->y()),
                 ClampToWithNaNTo0<float>(control_bounds->width()),
                 ClampToWithNaNTo0<float>(control_bounds->height())));
  const bool changed = new_control_bounds != control_bounds_;
  control_bounds_ = new_control_bounds;
  TRACE_EVENT1("ime", "EditContext::updateControlBounds", "control_bounds",
               control_bounds_.ToString());
  if (changed) {
    ScheduleTextInputStateUpdateIfActive();
  }
}

void EditContext::updateSelectionBounds(DOMRect* selection_bounds) {
  const gfx::Rect new_selection_bounds = gfx::ToEnclosingRect(
      gfx::RectF(ClampToWithNaNTo0<float>(selection_bounds->x()),
                 ClampToWithNaNTo0<float>(selection_bounds->y()),
                 ClampToWithNaNTo0<float>(selection_bounds->width()),
                 ClampToWithNaNTo0<float>(selection_bounds->height())));
  const bool changed = new_selection_bounds != selection_bounds_;
  selection_bounds_ = new_selection_bounds;
  TRACE_EVENT1("ime", "EditContext::updateSelectionBounds", "selection_bounds",
               selection_bounds_.ToString());
  if (changed) {
    ScheduleTextInputStateUpdateIfActive();
  }
}

void EditContext::ScheduleTextInputStateUpdateIfActive() {
  if (!RuntimeEnabledFeatures::EditContextBoundsUpdateSchedulesFrameEnabled()) {
    return;
  }
  // The EditContext may outlive its frame (e.g. after the document is
  // detached), so don't use GetInputMethodController(), which assumes a frame.
  LocalDOMWindow* window = DomWindow();
  if (!window) {
    return;
  }
  LocalFrame* frame = window->GetFrame();
  if (!frame ||
      frame->GetInputMethodController().GetActiveEditContext() != this) {
    return;
  }
  // WidgetBase::DidBeginMainFrame() calls UpdateTextInputState(), which sends
  // TextInputStateChanged if the EditContext bounds differ from what was last
  // sent. This runs even if the frame ends up having no visual updates, so
  // requesting an animation frame is sufficient, and multiple bounds updates
  // within one frame are coalesced into a single IPC.
  if (LocalFrameView* view = frame->View()) {
    view->ScheduleAnimation();
  }
}

void EditContext::updateText(uint32_t start,
                             uint32_t end,
                             const String& new_text,
                             ExceptionState& exception_state) {
  TRACE_EVENT("ime", "EditContext::updateText", "start", start, "end", end,
              "new_text", new_text);
  if (start > end) {
    std::swap(start, end);
  }
  if (end > text_.length()) {
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kEditContextUpdateTextRangeExceedsTextRange);
  }
  end = std::min(end, text_.length());
  start = std::min(start, end);

  if (OrderedSelectionEnd() > start) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kEditContextUpdateTextRangePrecedesOrOverlapsSelection);
  }

  uint32_t new_selection_start = selection_start_;
  uint32_t new_selection_end = selection_end_;
  uint32_t delta = new_text.length() - (end - start);

  const bool handle_update_during_composition = RuntimeEnabledFeatures::
      EditContextHandleTextOrSelectionUpdateDuringCompositionEnabled();
  const bool maintain_composition_range =
      handle_update_during_composition ||
      RuntimeEnabledFeatures::EditContextOnDemandEnabled();

  if (!has_composition_ && handle_update_during_composition) {
    if (selection_start_ >= end) {
      new_selection_start += delta;
    } else if (selection_start_ > start) {
      new_selection_start = start + new_text.length();
    }

    if (selection_end_ >= end) {
      new_selection_end += delta;
    } else if (selection_end_ > start) {
      new_selection_end = start + new_text.length();
    }
  }

  if (has_composition_ && composition_range_end_ > start) {
    if (composition_range_start_ >= end) {
      // Example:
      // Composition range: [3, 6], Update range: [1, 2]
      UseCounter::Count(
          GetExecutionContext(),
          WebFeature::kEditContextUpdateTextRangePrecedesCompositionRange);
      if (handle_update_during_composition) {
        new_selection_start += delta;
        new_selection_end += delta;
      }
      if (maintain_composition_range) {
        composition_range_start_ += delta;
        composition_range_end_ += delta;
      }
    } else {
      // Example:
      // Composition range: [3, 6], Update range: [4, 7]
      UseCounter::Count(
          GetExecutionContext(),
          WebFeature::kEditContextUpdateTextRangeOverlapsCompositionRange);
      if (maintain_composition_range) {
        // Abort the composition.
        CancelComposition();
        // Re-adjust offsets after removing current composition text.
        end = std::min(end, text_.length());
        start = std::min(start, end);

        new_selection_start = start + new_text.length();
        new_selection_end = new_selection_start;
      }
    }
  }

  text_ = StrCat(
      {text_.subview(0, start), new_text, text_.DeprecatedSubstring(end)});

  if (handle_update_during_composition) {
    SetSelection(new_selection_start, new_selection_end);
  }
}

void EditContext::invalidate() {
  CHECK(RuntimeEnabledFeatures::EditContextOnDemandEnabled());
  TRACE_EVENT0("ime", "EditContext::invalidate");
  if (has_composition_) {
    CancelComposition();
  }
  is_context_dirty_ = true;
  if (is_dispatching_context_request_) {
    invalidated_during_context_request_ = true;
  }
}

bool EditContext::CleanContextIfNeeded() {
  if (!is_context_dirty_ || is_dispatching_context_request_ ||
      !RuntimeEnabledFeatures::EditContextOnDemandEnabled()) {
    return false;
  }
  const String previous_text = text_;
  const uint32_t previous_selection_start = selection_start_;
  const uint32_t previous_selection_end = selection_end_;
  if (has_composition_) {
    // `has_composition_` can be true while dirty if `invalidate()` was called
    // from a `compositionstart` listener (before `SetComposition()` sets
    // `has_composition_ = true`). `CancelComposition()` synchronously fires
    // `textupdate` and `compositionend`, whose listeners may trigger a nested
    // `CleanContextIfNeeded()` that already cleaned the context.
    CancelComposition();
    if (!is_context_dirty_) {
      return text_ != previous_text ||
             selection_start_ != previous_selection_start ||
             selection_end_ != previous_selection_end;
    }
  }
  base::AutoReset<bool> dispatching(&is_dispatching_context_request_, true);
  base::AutoReset<bool> invalidated(&invalidated_during_context_request_,
                                    false);
  Event* event = Event::Create(event_type_names::kContextrequest);
  DispatchEvent(*event);
  if (selection_start_ > text_.length() || selection_end_ > text_.length()) {
    SetSelection(std::min(selection_start_, text_.length()),
                 std::min(selection_end_, text_.length()));
  }
  if (!invalidated_during_context_request_) {
    is_context_dirty_ = false;
  }
  const bool did_context_change =
      text_ != previous_text || selection_start_ != previous_selection_start ||
      selection_end_ != previous_selection_end;
  if (did_context_change) {
    ScheduleTextInputStateUpdateIfActive();
  }
  return did_context_change;
}

String EditContext::text() const {
  return text_;
}

uint32_t EditContext::selectionStart() const {
  return selection_start_;
}

uint32_t EditContext::selectionEnd() const {
  return selection_end_;
}

uint32_t EditContext::characterBoundsRangeStart() const {
  return character_bounds_range_start_;
}

const HeapVector<Member<HTMLElement>>& EditContext::attachedElements() {
  return attached_elements_;
}

const HeapVector<Member<DOMRect>> EditContext::characterBounds() {
  HeapVector<Member<DOMRect>> dom_rects;
  std::ranges::transform(
      character_bounds_, std::back_inserter(dom_rects),
      [](const gfx::Rect& bound) { return DOMRect::FromRect(bound); });
  return dom_rects;
}

void EditContext::GetLayoutBounds(gfx::Rect* control_bounds,
                                  gfx::Rect* selection_bounds) {
  // EditContext's coordinates are in CSS pixels, which need to be converted to
  // physical pixels before return.
  *control_bounds = gfx::ScaleToEnclosingRect(
      control_bounds_, DomWindow()->GetFrame()->DevicePixelRatio());
  *selection_bounds = gfx::ScaleToEnclosingRect(
      selection_bounds_, DomWindow()->GetFrame()->DevicePixelRatio());

  TRACE_EVENT2("ime", "EditContext::GetLayoutBounds", "control",
               control_bounds->ToString(), "selection",
               selection_bounds->ToString());
}

bool EditContext::SetComposition(
    const WebString& text,
    const std::vector<ui::ImeTextSpan>& ime_text_spans,
    const WebRange& replacement_range,
    int selection_start,
    int selection_end,
    mojom::blink::ImeState ime_state) {
  TRACE_EVENT("ime", "EditContext::SetComposition", "start", selection_start,
              "end", selection_end, "text", text.Utf8());
  if (text.IsEmpty()) {
    if (has_composition_) {
      // Receiving an empty text string is a signal to delete any text in the
      // composition range and terminate the composition
      OnCancelComposition();
    }
    return true;
  }
  const bool on_demand_enabled =
      RuntimeEnabledFeatures::EditContextOnDemandEnabled();
  if (on_demand_enabled) {
    const bool did_context_change = CleanContextIfNeeded();
    // Explicit `replacement_range` offsets computed before
    // `CleanContextIfNeeded()` are stale if `contextrequest` changed the
    // buffer/selection or kept the context dirty.
    if ((did_context_change || is_context_dirty_) &&
        !replacement_range.IsEmpty()) {
      return false;
    }
  }

  if (!has_composition_) {
    if (!DispatchCompositionStartEvent(text)) {
      return false;
    }
    has_composition_ = true;
  }

  WebRange actual_replacement_range = replacement_range;
  if (actual_replacement_range.IsEmpty()) {
    // If no composition range, the current selection will be replaced.
    if (composition_range_start_ == 0 && composition_range_end_ == 0) {
      actual_replacement_range = GetSelectionOffsets();
    }
    // Otherwise, the current composition range will be replaced.
    else {
      actual_replacement_range =
          WebRange(composition_range_start_,
                   composition_range_end_ - composition_range_start_);
    }
  }
  if (on_demand_enabled) {
    const int max_offset = base::saturated_cast<int>(text_.length());
    const int replacement_start =
        std::clamp(actual_replacement_range.StartOffset(), 0, max_offset);
    const int replacement_end = std::clamp(actual_replacement_range.EndOffset(),
                                           replacement_start, max_offset);
    actual_replacement_range =
        WebRange(replacement_start, replacement_end - replacement_start);
  }

  // Update the selection and buffer if the composition range has changed.
  String update_text(text);
  text_ = StrCat(
      {text_.subview(0, actual_replacement_range.StartOffset()), update_text,
       text_.DeprecatedSubstring(actual_replacement_range.EndOffset())});
  if (on_demand_enabled) {
    // Update the composition range before `DispatchTextUpdateEvent` in case a
    // `textupdate` listener cancels the composition (e.g. via `invalidate()`).
    composition_range_start_ = actual_replacement_range.StartOffset();
    composition_range_end_ =
        actual_replacement_range.StartOffset() + update_text.length();
  }

  // Fire textupdate and textformatupdate events to JS.
  // Note the EditContext's internal selection start is a global offset while
  // selection_start is a local offset computed from the beginning of the
  // inserted string.
  SetSelection(actual_replacement_range.StartOffset() + selection_start,
               actual_replacement_range.StartOffset() + selection_end);
  DispatchTextUpdateEvent(update_text, actual_replacement_range.StartOffset(),
                          actual_replacement_range.EndOffset(),
                          selection_start_, selection_end_);
  if (on_demand_enabled) {
    // A `textupdate` listener may cancel the composition (e.g. via
    // `invalidate()`), clearing `has_composition_`.
    if (!has_composition_) {
      return false;
    }
  } else {
    composition_range_start_ = actual_replacement_range.StartOffset();
    composition_range_end_ =
        actual_replacement_range.StartOffset() + update_text.length();
  }

  DispatchTextFormatEvent(ime_text_spans);
  if (on_demand_enabled && !has_composition_) {
    return false;
  }
  DispatchCharacterBoundsUpdateEvent(composition_range_start_,
                                     composition_range_end_);
  return true;
}

bool EditContext::SetComposition(
    const WebString& text,
    const std::vector<ui::ImeTextSpan>& ime_text_spans,
    const WebRange& replacement_range,
    int selection_start,
    int selection_end) {
  return SetComposition(text, ime_text_spans, replacement_range,
                        selection_start, selection_end,
                        mojom::blink::ImeState::kNone);
}

void EditContext::ClearCompositionState() {
  has_composition_ = false;
  composition_range_start_ = 0;
  composition_range_end_ = 0;
}

uint32_t EditContext::OrderedSelectionStart() const {
  return std::min(selection_start_, selection_end_);
}

uint32_t EditContext::OrderedSelectionEnd() const {
  return std::max(selection_start_, selection_end_);
}

bool EditContext::SetCompositionFromExistingText(
    int composition_start,
    int composition_end,
    const std::vector<ui::ImeTextSpan>& ime_text_spans) {
  TRACE_EVENT2("ime", "EditContext::SetCompositionFromExistingText", "start",
               composition_start, "end", composition_end);
  const bool on_demand_enabled =
      RuntimeEnabledFeatures::EditContextOnDemandEnabled();
  if (on_demand_enabled) {
    const bool did_context_change = CleanContextIfNeeded();
    // `composition_start` and `composition_end` are stale if `contextrequest`
    // changed the buffer/selection or kept the context dirty.
    if (did_context_change || is_context_dirty_) {
      return false;
    }
  }

  if (composition_start < 0 || composition_end < 0)
    return false;

  CHECK_GE(composition_end, composition_start);

  if (!has_composition_) {
    if (!DispatchCompositionStartEvent(""))
      return false;
    has_composition_ = true;
  }
  // composition_start and composition_end offsets are relative to the current
  // composition unit which should be smaller than the text's length.
  composition_start =
      std::min(composition_start, static_cast<int>(text_.length()));
  composition_end = std::min(composition_end, static_cast<int>(text_.length()));
  String update_text(
      text_.substr(composition_start, composition_end - composition_start));
  if (composition_range_start_ == 0 && composition_range_end_ == 0) {
    composition_range_start_ = composition_start;
    composition_range_end_ = composition_end;
  }

  DispatchTextUpdateEvent(update_text, composition_range_start_,
                          composition_range_end_, selection_start_,
                          selection_end_);
  // A `textupdate` or `textformatupdate` listener may cancel the composition
  // (e.g. via `invalidate()`), clearing `has_composition_`.
  if (on_demand_enabled && !has_composition_) {
    return false;
  }
  DispatchTextFormatEvent(ime_text_spans);
  if (on_demand_enabled && !has_composition_) {
    return false;
  }
  DispatchCharacterBoundsUpdateEvent(composition_range_start_,
                                     composition_range_end_);
  return true;
}

void EditContext::CancelComposition() {
  if (!has_composition_ ||
      (is_ending_composition_ &&
       RuntimeEnabledFeatures::EditContextOnDemandEnabled())) {
    return;
  }

  if (LocalDOMWindow* window = DomWindow()) {
    if (auto* web_frame = WebLocalFrameImpl::FromFrame(window->GetFrame())) {
      if (auto* widget = web_frame->LocalRootFrameWidget()) {
        widget->CancelComposition();
      }
    }
  }

  OnCancelComposition();
}

void EditContext::OnCancelComposition() {
  DCHECK(has_composition_);
  base::AutoReset<bool> ending_composition(&is_ending_composition_, true);

  // Delete the text in the composition range
  text_ = StrCat({text_.subview(0, composition_range_start_),
                  text_.DeprecatedSubstring(composition_range_end_)});

  // Place the selection where the deleted composition had been
  SetSelection(composition_range_start_, composition_range_start_);
  DispatchTextUpdateEvent(g_empty_string, composition_range_start_,
                          composition_range_end_, selection_start_,
                          selection_end_);

  DispatchTextFormatEvent(std::vector<ui::ImeTextSpan>());
  DispatchCompositionEndEvent(g_empty_string);
  ClearCompositionState();
}

bool EditContext::InsertText(const WebString& text) {
  TRACE_EVENT1("ime", "EditContext::InsertText", "text", text.Utf8());
  CleanContextIfNeeded();
  return InsertTextInternal(text);
}

bool EditContext::InsertTextInternal(const WebString& text) {
  String update_text(text);
  text_ = StrCat({text_.subview(0, OrderedSelectionStart()), update_text,
                  text_.DeprecatedSubstring(OrderedSelectionEnd())});
  uint32_t update_range_start = OrderedSelectionStart();
  uint32_t update_range_end = OrderedSelectionEnd();
  SetSelection(OrderedSelectionStart() + update_text.length(),
               OrderedSelectionStart() + update_text.length());
  DispatchTextUpdateEvent(update_text, update_range_start, update_range_end,
                          selection_start_, selection_end_);
  return true;
}

void EditContext::DeleteCurrentSelection() {
  CHECK_LE(selection_start_, text_.length());
  CHECK_LE(selection_end_, text_.length());
  if (selection_start_ == selection_end_)
    return;

  StringBuilder stringBuilder;
  stringBuilder.Append(StringView(text_, 0, OrderedSelectionStart()));
  stringBuilder.Append(StringView(text_, OrderedSelectionEnd()));
  text_ = stringBuilder.ReleaseString();

  if (RuntimeEnabledFeatures::
          EditContextSelectionUpdateBeforeTextUpdateEventEnabled()) {
    const uint32_t update_range_start = OrderedSelectionStart();
    const uint32_t update_range_end = OrderedSelectionEnd();
    SetSelection(update_range_start, update_range_start);
    DispatchTextUpdateEvent(g_empty_string, update_range_start,
                            update_range_end, selection_start_, selection_end_);
    return;
  }

  DispatchTextUpdateEvent(g_empty_string, OrderedSelectionStart(),
                          OrderedSelectionEnd(), OrderedSelectionStart(),
                          OrderedSelectionStart());

  SetSelection(selection_start_, selection_start_);
}

template <typename StateMachine>
wtf_size_t FindNextBoundaryOffset(const String& str, wtf_size_t current);

void EditContext::EnsureSelectionWithinTextBounds() {
  CleanContextIfNeeded();
  EnsureSelectionWithinTextBoundsInternal();
}

void EditContext::EnsureSelectionWithinTextBoundsInternal() {
  SetSelection(std::min(selection_start_, text_.length()),
               std::min(selection_end_, text_.length()));
}

void EditContext::DeleteBackward() {
  EnsureSelectionWithinTextBounds();
  // If the current selection is collapsed, delete one grapheme, otherwise,
  // delete whole selection.
  if (selection_start_ == selection_end_) {
    SetSelection(FindNextBoundaryOffset<BackwardGraphemeBoundaryStateMachine>(
                     text_, selection_start_),
                 selection_end_, /*sync_selection=*/false);
  }

  DeleteCurrentSelection();
}

void EditContext::DeleteForward() {
  EnsureSelectionWithinTextBounds();
  if (selection_start_ == selection_end_) {
    SetSelection(selection_start_,
                 FindNextBoundaryOffset<ForwardGraphemeBoundaryStateMachine>(
                     text_, selection_start_),
                 /*sync_selection=*/false);
  }

  DeleteCurrentSelection();
}

void EditContext::DeleteWordBackward() {
  EnsureSelectionWithinTextBounds();
  if (selection_start_ == selection_end_) {
    String text16bit(text_);
    text16bit.Ensure16Bit();
    // TODO(shihken): implement platform behaviors when the spec is finalized.
    SetSelection(FindNextWordBackward(text16bit.Span16(), selection_end_),
                 selection_end_, /*sync_selection=*/false);
  }

  DeleteCurrentSelection();
}

void EditContext::DeleteWordForward() {
  EnsureSelectionWithinTextBounds();
  if (selection_start_ == selection_end_) {
    String text16bit(text_);
    text16bit.Ensure16Bit();
    // TODO(shihken): implement platform behaviors when the spec is finalized.
    SetSelection(selection_start_,
                 FindNextWordForward(text16bit.Span16(), selection_start_),
                 /*sync_selection=*/false);
  }

  DeleteCurrentSelection();
}

bool EditContext::CommitText(const WebString& text,
                             const std::vector<ui::ImeTextSpan>& ime_text_spans,
                             const WebRange& replacement_range,
                             int relative_caret_position) {
  TRACE_EVENT("ime", "EditContext::CommitText", "range_start",
              replacement_range.StartOffset(), "range_end",
              replacement_range.EndOffset(), "relative_caret_position",
              relative_caret_position, "text", text.Utf8());
  if (RuntimeEnabledFeatures::EditContextOnDemandEnabled()) {
    const bool did_context_change = CleanContextIfNeeded();
    if (!DomWindow() || !DomWindow()->GetFrame()) {
      return false;
    }
    // Explicit `replacement_range` offsets computed before
    // `CleanContextIfNeeded()` are stale if `contextrequest` changed the
    // buffer/selection or kept the context dirty.
    if ((did_context_change || is_context_dirty_) &&
        !replacement_range.IsEmpty()) {
      return false;
    }
  }

  if (!RuntimeEnabledFeatures::EditContextBeforeInputForImeEnabled() ||
      has_composition_) {
    return CommitTextInternal(text, ime_text_spans, replacement_range,
                              relative_caret_position);
  }

  // A `contextrequest` listener may have detached the frame/document or
  // deactivated this EditContext.
  if (!DomWindow() || !DomWindow()->GetFrame() ||
      GetInputMethodController().GetActiveEditContext() != this) {
    return false;
  }

  // Outside of a composition, committed text is inserted the way a keystroke
  // is, so the commit follows a similar path: the selection is first set to
  // the explicit replacement range (if one); 'beforeinput' is then dispatched;
  // the text is finally inserted at the post-handler selection. This lets a
  // 'beforeinput' handler redirect the insertion with updateSelection() or
  // updateText().
  if (!replacement_range.IsEmpty()) {
    SetSelection(std::max(0, std::min(replacement_range.StartOffset(),
                                      static_cast<int>(text_.length()))),
                 std::max(0, std::min(replacement_range.EndOffset(),
                                      static_cast<int>(text_.length()))));
  }

  const bool dirty_before_beforeinput = is_context_dirty_;
  if (!DispatchBeforeInputEventForInsertion(text)) {
    return false;
  }

  if (!dirty_before_beforeinput && is_context_dirty_) {
    CleanContextIfNeeded();
    if (!DomWindow() || !DomWindow()->GetFrame() ||
        GetInputMethodController().GetActiveEditContext() != this) {
      return false;
    }
  }

  EnsureSelectionWithinTextBoundsInternal();
  return InsertTextInternal(text);
}

bool EditContext::CommitTextInternal(
    const WebString& text,
    const std::vector<ui::ImeTextSpan>& ime_text_spans,
    const WebRange& replacement_range,
    int relative_caret_position) {
  // Fire textupdate and textformatupdate events to JS.
  // ime_text_spans can have multiple format updates so loop through and fire
  // events accordingly.
  // Update the cached selection too.
  String update_text(text);

  WebRange actual_replacement_range = replacement_range;
  if (actual_replacement_range.IsEmpty()) {
    if (has_composition_) {
      CHECK_GE(composition_range_end_, composition_range_start_);
      actual_replacement_range =
          WebRange(composition_range_start_,
                   composition_range_end_ - composition_range_start_);
    } else {
      actual_replacement_range = GetSelectionOffsets();
    }
  }
  if (RuntimeEnabledFeatures::EditContextOnDemandEnabled()) {
    const int max_offset = base::saturated_cast<int>(text_.length());
    const int replacement_start =
        std::clamp(actual_replacement_range.StartOffset(), 0, max_offset);
    const int replacement_end = std::clamp(actual_replacement_range.EndOffset(),
                                           replacement_start, max_offset);
    actual_replacement_range =
        WebRange(replacement_start, replacement_end - replacement_start);
  }

  text_ = StrCat(
      {text_.subview(0, actual_replacement_range.StartOffset()), update_text,
       text_.DeprecatedSubstring(actual_replacement_range.EndOffset())});
  SetSelection(actual_replacement_range.StartOffset() + update_text.length(),
               actual_replacement_range.StartOffset() + update_text.length());

  {
    base::AutoReset<bool> ending_composition(&is_ending_composition_,
                                             has_composition_);
    DispatchTextUpdateEvent(update_text, actual_replacement_range.StartOffset(),
                            actual_replacement_range.EndOffset(),
                            selection_start_, selection_end_);
    // Fire composition end event.
    if (!text.IsEmpty() && has_composition_) {
      DispatchTextFormatEvent(std::vector<ui::ImeTextSpan>());
      DispatchCompositionEndEvent(text);
    }
  }

  ClearCompositionState();
  return true;
}

bool EditContext::FinishComposingText(
    ConfirmCompositionBehavior selection_behavior) {
  TRACE_EVENT0("ime", "EditContext::FinishComposingText");
  if (finish_composing_in_progress_ ||
      (is_ending_composition_ &&
       RuntimeEnabledFeatures::EditContextOnDemandEnabled())) {
    return false;
  }
  finish_composing_in_progress_ =
      RuntimeEnabledFeatures::EditContextAssignmentAsPerSpecEnabled();
  int text_length = 0;
  if (has_composition_) {
    base::AutoReset<bool> ending_composition(&is_ending_composition_, true);
    String text = text_.DeprecatedSubstring(
        composition_range_start_,
        composition_range_end_ - composition_range_start_);
    text_length = text.length();
    DispatchTextFormatEvent(std::vector<ui::ImeTextSpan>());
    DispatchCompositionEndEvent(text);
  } else {
    text_length = OrderedSelectionEnd() - OrderedSelectionStart();
  }

  if (selection_behavior == kDoNotKeepSelection) {
    SetSelection(selection_start_ + text_length, selection_end_ + text_length);
  }

  ClearCompositionState();
  finish_composing_in_progress_ = false;
  return true;
}

void EditContext::ExtendSelectionAndDelete(int before, int after) {
  TRACE_EVENT2("ime", "EditContext::ExtendSelectionAndDelete", "before", before,
               "after", after);
  CleanContextIfNeeded();
  before = std::min(before, static_cast<int>(OrderedSelectionStart()));
  after = std::min(after, static_cast<int>(text_.length()));
  text_ = StrCat({text_.subview(0, OrderedSelectionStart() - before),
                  text_.DeprecatedSubstring(OrderedSelectionEnd() + after)});
  const uint32_t update_range_start = OrderedSelectionStart() - before;
  const uint32_t update_range_end = OrderedSelectionEnd() + after;
  SetSelection(OrderedSelectionStart() - before,
               OrderedSelectionStart() - before);
  DispatchTextUpdateEvent(g_empty_string, update_range_start, update_range_end,
                          selection_start_, selection_end_);
}

void EditContext::ExtendSelectionAndReplace(int before,
                                            int after,
                                            const WebString& text) {
  TRACE_EVENT("ime", "EditContext::ExtendSelectionAndReplace", "before", before,
              "after", after, "text", text.Utf8());

  ExtendSelectionAndDelete(before, after);
  CommitTextInternal(text, std::vector<ui::ImeTextSpan>(), WebRange(), 0);
}

void EditContext::DeleteSurroundingText(int before, int after) {
  TRACE_EVENT2("ime", "EditContext::DeleteSurroundingText", "before", before,
               "after", after);
  CleanContextIfNeeded();
  DeleteSurroundingTextInternal(before, after);
}

void EditContext::DeleteSurroundingTextInternal(int before, int after) {
  const bool is_backwards_selection = selection_start_ > selection_end_;

  // Safe clamping to avoid unsigned underflow and negative before / after.
  int clamped_before =
      std::max(0, std::min(before, static_cast<int>(OrderedSelectionStart())));
  int clamped_after = std::max(
      0, std::min(after,
                  static_cast<int>(text_.length() - OrderedSelectionEnd())));

  const uint32_t update_range_start = OrderedSelectionStart() - clamped_before;
  const uint32_t update_range_end = OrderedSelectionEnd() + clamped_after;

  text_ =
      StrCat({text_.subview(0, update_range_start),
              text_.subview(OrderedSelectionStart(),
                            OrderedSelectionEnd() - OrderedSelectionStart()),
              text_.subview(update_range_end)});
  SetSelection(
      update_range_start,
      OrderedSelectionEnd() - (OrderedSelectionStart() - update_range_start));
  CHECK_GE(selection_end_, selection_start_);
  String update_event_text(text_.DeprecatedSubstring(
      selection_start_, selection_end_ - selection_start_));

  if (is_backwards_selection) {
    SetSelection(selection_end_, selection_start_);
  }

  DispatchTextUpdateEvent(update_event_text, update_range_start,
                          update_range_end, selection_start_, selection_end_);
}

void EditContext::DeleteSurroundingTextInCodePoints(int before, int after) {
  TRACE_EVENT2("ime", "EditContext::DeleteSurroundingTextInCodePoints",
               "before", before, "after", after);
  DCHECK_GE(before, 0);
  DCHECK_GE(after, 0);
  CleanContextIfNeeded();

  // 8-bit characters are Latin-1 characters, so the deletion lengths are
  // trivial.
  if (text_.Is8Bit()) {
    DeleteSurroundingTextInternal(before, after);
    return;
  }

  const std::optional<int> before_length =
      CalculateBeforeDeletionLengthsInCodePoints(
          text_, before, static_cast<int>(OrderedSelectionStart()));
  if (!before_length) {
    return;
  }
  const std::optional<int> after_length =
      CalculateAfterDeletionLengthsInCodePoints(
          text_, after, static_cast<int>(OrderedSelectionEnd()));
  if (!after_length) {
    return;
  }

  DeleteSurroundingTextInternal(*before_length, *after_length);
}

void EditContext::SetSelectionFromIME(int start, int end) {
  TRACE_EVENT2("ime", "EditContext::SetSelectionFromIME", "start", start, "end",
               end);
  if (RuntimeEnabledFeatures::EditContextOnDemandEnabled()) {
    const bool did_context_change = CleanContextIfNeeded();
    // `start` and `end` are stale if `contextrequest` changed the
    // buffer/selection or kept the context dirty.
    if (did_context_change || is_context_dirty_) {
      return;
    }
    const int max_offset = base::saturated_cast<int>(text_.length());
    start = std::clamp(start, 0, max_offset);
    end = std::clamp(end, 0, max_offset);
  }
  if (start == base::saturated_cast<int>(selection_start_) &&
      end == base::saturated_cast<int>(selection_end_)) {
    return;
  }
  SetSelection(start, end);
  DispatchTextUpdateEvent(g_empty_string, /*update_range_start=*/0,
                          /*update_range_end=*/0, selection_start_,
                          selection_end_);
}

void EditContext::SetSelection(int start, int end, bool sync_selection) {
  TRACE_EVENT2("ime", "EditContext::SetSelection", "start", start, "end", end);

  if (start == base::saturated_cast<int>(selection_start_) &&
      end == base::saturated_cast<int>(selection_end_)) {
    return;
  }

  selection_start_ = start;
  selection_end_ = end;

  if (sync_selection && DomWindow() && DomWindow()->GetFrame()) {
    DomWindow()->GetFrame()->Client()->DidChangeSelection(
        /*is_selection_empty=*/selection_start_ == selection_end_,
        blink::SyncCondition::kNotForced);
  }
}

void EditContext::AttachElement(HTMLElement* element_to_attach) {
  if (std::ranges::contains(attached_elements_, element_to_attach,
                            &Member<HTMLElement>::Get)) {
    return;
  }

  // Currently an EditContext can only have one associated element.
  // However, the spec is written with the expectation that this limit may be
  // relaxed in the future; e.g. attachedElements() returns a list. For now, the
  // EditContext implementation still uses a list of attached_elements_, but
  // this could be changed to just a single Element pointer. See
  // https://w3c.github.io/edit-context/#editcontext-interface
  CHECK(attached_elements_.empty())
      << "An EditContext can be only be associated with a single element";

  // We assume throughout this class that since EditContext is only associated
  // with at most one element, it can only have one ExecutionContext. If things
  // change such that an EditContext can be associated with multiple elements,
  // the way we manage the ExecutionContext will need to be reworked such
  // that we return the ExecutionContext of the element that has most recently
  // received focus.
  execution_context_ = element_to_attach->GetExecutionContext();

  attached_elements_.push_back(element_to_attach);
}

void EditContext::DetachElement(HTMLElement* element_to_detach) {
  auto it = std::ranges::find(attached_elements_, element_to_detach,
                              &Member<HTMLElement>::Get);

  if (it != attached_elements_.end())
    attached_elements_.erase(it);
}

WebTextInputInfo EditContext::TextInputInfo() {
  // Note: Do not call CleanContextIfNeeded() here.
  // WidgetBase::DidBeginMainFrame calls UpdateTextInputState() ->
  // TextInputInfo() on every animation frame, so pulling here would eagerly
  // fire `contextrequest` on every frame after `invalidate()`. Instead,
  // `CleanContextIfNeeded()` is called on demand when an IME editing operation
  // or browser context read actually runs.
  // TODO(crbug.com/587428137): Plumb dirty/freshness metadata to browser
  // `TextInputState` so native OS IME reads (Windows TSF, macOS
  // `NSTextInputClient`) can refresh stale surrounding text on demand before
  // enabling `EditContextOnDemand` by default.
  WebTextInputInfo info;
  // Fetch all the text input info from edit context.
  info.node_id = GetInputMethodController().NodeIdOfFocusedElement();
  info.action = GetInputMethodController().InputActionOfFocusedElement();
  info.input_mode = GetInputMethodController().InputModeOfFocusedElement();
  info.type = GetInputMethodController().TextInputType();
  info.virtual_keyboard_policy =
      GetInputMethodController().VirtualKeyboardPolicyOfFocusedElement();
  info.value = text();
  info.flags = GetInputMethodController().TextInputFlags();
  info.selection_start = OrderedSelectionStart();
  info.selection_end = OrderedSelectionEnd();
  if (has_composition_) {
    info.composition_start = composition_range_start_;
    info.composition_end = composition_range_end_;
  }
  return info;
}

WebRange EditContext::CompositionRange() const {
  return WebRange(composition_range_start_,
                  composition_range_end_ - composition_range_start_);
}

bool EditContext::GetCompositionCharacterBounds(
    std::vector<gfx::Rect>& bounds) {
  if (!HasValidCompositionBounds()) {
    return false;
  }

  TRACE_EVENT1("ime", "EditContext::GetCompositionCharacterBounds", "size",
               character_bounds_.size());

  bounds.clear();
  std::ranges::for_each(
      character_bounds_, [&bounds, this](auto& bound_in_css_pixels) {
        // EditContext's coordinates are in CSS pixels, which need to be
        // converted to physical pixels before return.
        auto result_bounds = gfx::ScaleToEnclosingRect(
            bound_in_css_pixels, DomWindow()->GetFrame()->DevicePixelRatio());
        bounds.push_back(result_bounds);
        TRACE_EVENT1("ime", "EditContext::GetCompositionCharacterBounds",
                     "charBounds", result_bounds.ToString());
      });

  return true;
}

bool EditContext::FirstRectForCharacterRange(uint32_t location,
                                             uint32_t length,
                                             gfx::Rect& rect_in_viewport) {
  gfx::Rect rect_in_css_pixels;
  bool found_rect = false;

  if (HasValidCompositionBounds()) {
    WebRange range = this->CompositionRange();
    CHECK_GE(range.StartOffset(), 0);
    CHECK_GE(range.EndOffset(), 0);

    // If the requested range is within the current composition range,
    // we'll use that to provide the result.
    if (base::saturated_cast<int>(location) >= range.StartOffset() &&
        base::saturated_cast<int>(location + length) <= range.EndOffset()) {
      const wtf_size_t start_in_composition =
          base::checked_cast<wtf_size_t>(location - range.StartOffset());
      const wtf_size_t end_in_composition = base::checked_cast<wtf_size_t>(
          location + length - range.StartOffset());
      if (length == 0) {
        if (start_in_composition == character_bounds_.size()) {
          // Zero-width rect after the last character in the composition range
          rect_in_css_pixels =
              gfx::Rect(character_bounds_[start_in_composition - 1].right(),
                        character_bounds_[start_in_composition - 1].y(), 0,
                        character_bounds_[start_in_composition - 1].height());
        } else {
          // Zero-width rect before the next character in the composition range
          rect_in_css_pixels =
              gfx::Rect(character_bounds_[start_in_composition].x(),
                        character_bounds_[start_in_composition].y(), 0,
                        character_bounds_[start_in_composition].height());
        }
      } else {
        rect_in_css_pixels = character_bounds_[start_in_composition];
        for (wtf_size_t i = start_in_composition + 1; i < end_in_composition;
             ++i) {
          rect_in_css_pixels.Union(character_bounds_[i]);
        }
      }
      found_rect = true;
    }
  }

  // If we couldn't get a result from the composition bounds then we'll fall
  // back to using the selection bounds, since these will generally be close to
  // where the composition is happening.
  if (!found_rect && selection_bounds_ != gfx::Rect()) {
    rect_in_css_pixels = selection_bounds_;
    found_rect = true;
  }

  // If we have neither composition bounds nor selection bounds, we'll fall back
  // to using the control bounds. In this case the IME might not be drawn
  // exactly in the right spot, but will at least be adjacent to the editable
  // region rather than in the corner of the screen.
  if (!found_rect && control_bounds_ != gfx::Rect()) {
    rect_in_css_pixels = control_bounds_;
    found_rect = true;
  }

  if (found_rect) {
    // EditContext's coordinates are in CSS pixels, which need to be converted
    // to physical pixels before return.
    rect_in_viewport = gfx::ScaleToEnclosingRect(
        rect_in_css_pixels, DomWindow()->GetFrame()->DevicePixelRatio());
  }

  return found_rect;
}

bool EditContext::HasValidCompositionBounds() const {
  WebRange composition_range = CompositionRange();
  if (composition_range.IsEmpty()) {
    return false;
  }

  // The number of character bounds provided by the authors has to be the same
  // as the length of the composition (as we request in
  // CompositionCharacterBoundsUpdate event).
  return (base::saturated_cast<int>(character_bounds_.size()) ==
          composition_range.length());
}

WebRange EditContext::GetSelectionOffsets() const {
  return WebRange(OrderedSelectionStart(),
                  OrderedSelectionEnd() - OrderedSelectionStart());
}

void EditContext::Trace(Visitor* visitor) const {
  ActiveScriptWrappable::Trace(visitor);
  EventTarget::Trace(visitor);
  NodeRareDataField::Trace(visitor);
  visitor->Trace(attached_elements_);
  visitor->Trace(execution_context_);
}

}  // namespace blink
