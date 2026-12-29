// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/ime/ash/input_method_ash.h"

#include <stddef.h>

#include <algorithm>
#include <cstring>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "ash/constants/ash_features.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/char_iterator.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/default_clock.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/ime_keyboard.h"
#include "ui/base/ime/ash/input_method_manager.h"
#include "ui/base/ime/ash/text_input_method.h"
#include "ui/base/ime/ash/typing_session_manager.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/constants.h"
#include "ui/base/ime/events.h"
#include "ui/base/ime/ime_key_event_dispatcher.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/ozone/events_ozone.h"
#include "ui/gfx/geometry/rect.h"

namespace ash {

namespace {

using ::ui::CompositionText;
using ::ui::TextInputClient;

template <typename T>
T ConvertTextInputFlagToEnum(int flags, int flag_on_value, int flag_off_value) {
  if (flags & flag_on_value) {
    return T::kEnabled;
  }
  if (flags & flag_off_value) {
    return T::kDisabled;
  }
  return T::kUnspecified;
}

AutocapitalizationMode ConvertAutocapitalizationMode(int flags) {
  if (flags & ui::TEXT_INPUT_FLAG_AUTOCAPITALIZE_NONE) {
    return AutocapitalizationMode::kNone;
  }
  if (flags & ui::TEXT_INPUT_FLAG_AUTOCAPITALIZE_CHARACTERS) {
    return AutocapitalizationMode::kCharacters;
  }
  if (flags & ui::TEXT_INPUT_FLAG_AUTOCAPITALIZE_WORDS) {
    return AutocapitalizationMode::kWords;
  }
  if (flags & ui::TEXT_INPUT_FLAG_AUTOCAPITALIZE_SENTENCES) {
    return AutocapitalizationMode::kSentences;
  }
  return AutocapitalizationMode::kUnspecified;
}

// Returns false when `client` has an active non-empty selection that is not
// covered by a non-empty `composition_range` (for example, an async
// `SetComposingRange()` computed from an earlier collapsed caret arriving after
// the field's text was selected), preventing subsequent composition updates
// from replacing only a partial range instead of the active selection. An empty
// `composition_range` only clears existing composition, so it is always
// allowed.
bool CanApplyCompositionRange(const TextInputClient& client,
                              const gfx::Range& composition_range) {
  if (composition_range.is_empty()) {
    return true;
  }
  gfx::Range selection_range;
  if (!client.GetEditableSelectionRange(&selection_range) ||
      selection_range.is_empty()) {
    return true;
  }
  return composition_range.Contains(selection_range);
}

}  // namespace

TextInputMethod* GetEngine() {
  auto* bridge = IMEBridge::Get();
  return bridge ? bridge->GetCurrentEngineHandler() : nullptr;
}

// InputMethodAsh implementation -----------------------------------------
InputMethodAsh::InputMethodAsh(
    ui::ImeKeyEventDispatcher* ime_key_event_dispatcher)
    : InputMethodBase(ime_key_event_dispatcher),
      typing_session_manager_(base::DefaultClock::GetInstance()) {
  ResetContext();
}

InputMethodAsh::~InputMethodAsh() {
  ConfirmComposition(/* reset_engine */ true);
  // We are dead, so we need to ask the client to stop relying on us.
  OnInputMethodChanged();

  if (IMEBridge::Get() && IMEBridge::Get()->GetInputContextHandler() == this) {
    IMEBridge::Get()->SetInputContextHandler(nullptr);
  }
  typing_session_manager_.EndAndRecordSession();
}

InputMethodAsh::PendingSetCompositionRange::PendingSetCompositionRange(
    const gfx::Range& range,
    const std::vector<ui::ImeTextSpan>& text_spans,
    bool after_pending_commit)
    : range(range),
      text_spans(text_spans),
      after_pending_commit(after_pending_commit) {}

InputMethodAsh::PendingSetCompositionRange::PendingSetCompositionRange(
    const PendingSetCompositionRange& other) = default;

InputMethodAsh::PendingSetCompositionRange::~PendingSetCompositionRange() =
    default;

InputMethodAsh::PendingAutocorrectRange::PendingAutocorrectRange(
    const gfx::Range& range,
    TextInputTarget::SetAutocorrectRangeDoneCallback callback)
    : range(range), callback(std::move(callback)) {}

InputMethodAsh::PendingAutocorrectRange::~PendingAutocorrectRange() = default;

ui::EventDispatchDetails InputMethodAsh::DispatchKeyEvent(ui::KeyEvent* event) {
  CHECK(!(event->flags() & ui::EF_IS_SYNTHESIZED), base::NotFatalUntil::M163);

  // For OS_CHROMEOS build of Chrome running on Linux, the IME keyboard cannot
  // track the Caps Lock state by itself, so need to call SetCapsLockEnabled()
  // method to reflect the Caps Lock state by the key event.
  auto* manager = input_method::InputMethodManager::Get();
  if (manager) {
    input_method::ImeKeyboard* keyboard = manager->GetImeKeyboard();
    if (keyboard && event->type() == ui::EventType::kKeyPressed &&
        event->key_code() != ui::VKEY_CAPITAL &&
        keyboard->IsCapsLockEnabled() != event->IsCapsLockOn()) {
      // Synchronize the keyboard state with event's state if they do not
      // match. Do not synchronize for Caps Lock key because it is already
      // handled in event rewriter.
      keyboard->SetCapsLockEnabled(event->IsCapsLockOn());
    }

    // For JP106 language input keys, makes sure they can be passed to the app
    // so that the VDI web apps can be supported. See https://crbug.com/816341.
    // VKEY_CONVERT: Henkan key
    // VKEY_NONCONVERT: Muhenkan key
    // VKEY_DBE_SBCSCHAR/VKEY_DBE_DBCSCHAR: ZenkakuHankaku key
    input_method::InputMethodManager::State* state =
        manager->GetActiveIMEState().get();
    if (event->type() == ui::EventType::kKeyPressed && state) {
      bool language_input_key = true;
      switch (event->key_code()) {
        case ui::VKEY_CONVERT:
          state->ChangeInputMethodToJpIme();
          break;
        case ui::VKEY_NONCONVERT:
          state->ChangeInputMethodToJpKeyboard();
          break;
        case ui::VKEY_DBE_SBCSCHAR:
        case ui::VKEY_DBE_DBCSCHAR:
          state->ToggleInputMethodForJpIme();
          break;
        default:
          language_input_key = false;
          break;
      }
      if (language_input_key) {
        // Dispatches the event to app/blink.
        // TODO(shuchen): Eventually, the language input keys should be handed
        // over to the IME extension to process. And IMF can handle if the IME
        // extension didn't handle.
        return DispatchKeyEventPostIME(event);
      }
    }
  }

  // Simply forward the key event if there's no focused TextInputClient.
  // Dead keys cannot be supported in this case because composition and commit
  // are not supported.
  if (GetTextInputClient() == nullptr) {
    return DispatchKeyEventPostIME(event);
  }

  // If |context_| is not usable, then we can only dispatch the key event as is.
  // We only dispatch the key event to input method when the |context_| is an
  // normal input field (not a password field).
  // Note: We need to send the key event to ibus even if the |context_| is not
  // enabled, so that ibus can have a chance to enable the |context_|.
  if (IsPasswordOrNoneInputFieldFocused() || !GetEngine()) {
    if (event->type() == ui::EventType::kKeyPressed) {
      if (ExecuteCharacterComposer(*event)) {
        // Treating as PostIME event if character composer handles key event and
        // generates some IME event,
        return ProcessKeyEventPostIME(
            event, ui::ime::KeyEventHandledState::kHandledByIME,
            /* stopped_propagation */ true);
      }
      return ProcessUnfilteredKeyPressEvent(event);
    }
    return DispatchKeyEventPostIME(event);
  }

  // Resets previous event dispatch details before invoking IME engine's
  // `ProcessKeyEvent`. `ProcessKeyEventDone` sets its value when it
  // re-dispatches the key events. If `ProcessKeyEventDone` is invoked
  // synchronously by `ProcessKeyEvent`, `dispatch_details_` would have correct
  // dispatch details data to return. This is important because an `EventTarget`
  // could be destroyed under `ProcessKeyEventDone`.
  // See http://crbug.com/1392491.
  dispatch_details_.reset();

  base::ScopedClosureRunner in_flight = StartHandlingKeyEvent();
  GetEngine()->ProcessKeyEvent(
      *event, base::BindOnce(&InputMethodAsh::ProcessKeyEventDone,
                             weak_ptr_factory_.GetWeakPtr(),
                             // Pass the ownership of the new copied event.
                             base::Owned(new ui::KeyEvent(*event)),
                             std::move(in_flight)));
  return dispatch_details_.value_or(ui::EventDispatchDetails());
}

void InputMethodAsh::ProcessKeyEventDone(
    ui::KeyEvent* event,
    base::ScopedClosureRunner in_flight,
    ui::ime::KeyEventHandledState handled_state) {
  CHECK(event, base::NotFatalUntil::M163);
  in_flight.ReplaceClosure(base::BindOnce(
      &InputMethodAsh::FinishHandlingKeyEvent, weak_ptr_factory_.GetWeakPtr()));
  bool is_handled_by_char_composer = false;
  if (event->type() == ui::EventType::kKeyPressed) {
    if (handled_state != ui::ime::KeyEventHandledState::kNotHandled) {
      // IME event has a priority to be handled, so that character composer
      // should be reset.
      character_composer_.Reset();
    } else {
      // If IME does not handle key event, passes keyevent to character composer
      // to be able to compose complex characters.
      is_handled_by_char_composer = ExecuteCharacterComposer(*event);

      if (!is_handled_by_char_composer &&
          !ui::KeycodeConverter::IsDomKeyForModifier(event->GetDomKey())) {
        // If the character composer didn't handle it either, then confirm any
        // composition text before forwarding the key event. We ignore modifier
        // keys because, for example, if the IME handles Shift+A, then we don't
        // want the Shift key to confirm the composition text. Only confirm the
        // composition text when the IME does not handle the full key combo.
        ConfirmComposition(/* reset_engine */ true);
      }
    }
  }
  if (event->type() == ui::EventType::kKeyPressed ||
      event->type() == ui::EventType::kKeyReleased) {
    ui::ime::KeyEventHandledState handled_state_to_process =
        is_handled_by_char_composer
            ? ui::ime::KeyEventHandledState::kHandledByIME
            : handled_state;
    dispatch_details_ = ProcessKeyEventPostIME(event, handled_state_to_process,
                                               /* stopped_propagation */ false);
  }
  // The key event is no longer in flight. If the engine drops the callback
  // instead, `in_flight`'s destructor runs `OnKeyEventCallbackDropped()`.
  in_flight.RunAndReset();
}

base::ScopedClosureRunner InputMethodAsh::StartHandlingKeyEvent() {
  ++num_handling_key_events_;
  return base::ScopedClosureRunner(
      base::BindOnce(&InputMethodAsh::OnKeyEventCallbackDropped,
                     weak_ptr_factory_.GetWeakPtr()));
}

void InputMethodAsh::FinishHandlingKeyEvent() {
  CHECK_GT(num_handling_key_events_, 0u);
  --num_handling_key_events_;
}

void InputMethodAsh::OnKeyEventCallbackDropped() {
  FinishHandlingKeyEvent();
  if (IsHandlingKeyEvent()) {
    return;  // A still-in-flight key event will flush pending results.
  }
  // Nothing will flush results buffered for the dropped key event, so discard
  // them to avoid leaking stale pending state into subsequent operations.
  pending_composition_ = std::nullopt;
  pending_composition_range_.reset();
  pending_commit_ = std::nullopt;
  composition_changed_ = false;
  if (pending_autocorrect_range_) {
    std::move(pending_autocorrect_range_->callback).Run(false);
    pending_autocorrect_range_.reset();
  }
}

void InputMethodAsh::OnTextInputTypeChanged(TextInputClient* client) {
  if (!IsTextInputClientFocused(client)) {
    return;
  }

  UpdateContextFocusState();

  TextInputMethod* engine = GetEngine();
  if (engine) {
    const TextInputMethod::InputContext context = GetInputContext();
    // When focused input client is not changed, a text input type change
    // should cause blur/focus events to engine. The focus in to or out from
    // password field should also notify engine.
    engine->Blur();
    engine->Focus(context);
  }

  OnCaretBoundsChanged(client);

  InputMethodBase::OnTextInputTypeChanged(client);
}

void InputMethodAsh::OnCaretBoundsChanged(const TextInputClient* client) {
  if (IsTextInputTypeNone() || !IsTextInputClientFocused(client)) {
    return;
  }

  // Synchronous callouts below can re-enter focus handling and detach or
  // destroy the focused client. Hold it weakly and re-validate after every
  // callout before dereferencing it again.
  const base::WeakPtr<TextInputClient> weak_text_input_client_ptr =
      GetTextInputClient()->AsWeakPtr();

  NotifyTextInputCaretBoundsChanged(weak_text_input_client_ptr.get());

  if (!IsTextInputClientValid(weak_text_input_client_ptr) ||
      IsPasswordOrNoneInputFieldFocused()) {
    return;
  }

  // The current text input type should not be NONE if |context_| is focused.
  CHECK(weak_text_input_client_ptr.get() == GetTextInputClient(),
        base::NotFatalUntil::M163);
  CHECK(!IsTextInputTypeNone(), base::NotFatalUntil::M163);

  TextInputMethod* engine = GetEngine();
  if (engine) {
    engine->SetCaretBounds(weak_text_input_client_ptr->GetCaretBounds());
    if (!IsTextInputClientValid(weak_text_input_client_ptr)) {
      return;
    }
  }

  IMECandidateWindowHandlerInterface* candidate_window =
      IMEBridge::Get()->GetCandidateWindowHandler();
  IMEAssistiveWindowHandlerInterface* assistive_window =
      IMEBridge::Get()->GetAssistiveWindowHandler();
  if (!candidate_window && !assistive_window) {
    return;
  }

  const gfx::Rect caret_rect = weak_text_input_client_ptr->GetCaretBounds();

  gfx::Rect composition_bounds;
  if (weak_text_input_client_ptr->HasCompositionText()) {
    weak_text_input_client_ptr->GetCompositionCharacterBounds(
        0, &composition_bounds);
  }

  // Pepper doesn't support composition bounds, so fall back to caret bounds to
  // avoid a bad user experience (the IME window moved to upper left corner).
  if (composition_bounds.IsEmpty()) {
    composition_bounds = caret_rect;
  }
  if (candidate_window) {
    candidate_window->SetCursorAndCompositionBounds(caret_rect,
                                                    composition_bounds);
    if (!IsTextInputClientValid(weak_text_input_client_ptr)) {
      return;
    }
  }

  if (assistive_window) {
    Bounds bounds;
    bounds.caret = caret_rect;
    bounds.autocorrect =
        weak_text_input_client_ptr->GetAutocorrectCharacterBounds();
    if (bounds.autocorrect.IsEmpty()) {
      bounds.autocorrect = caret_rect;
    }
    assistive_window->SetBounds(bounds);
    if (!IsTextInputClientValid(weak_text_input_client_ptr)) {
      return;
    }
  }

  gfx::Range text_range;
  gfx::Range selection_range;
  std::u16string surrounding_text;
  if (!weak_text_input_client_ptr->GetTextRange(&text_range) ||
      !weak_text_input_client_ptr->GetTextFromRange(text_range,
                                                    &surrounding_text) ||
      !weak_text_input_client_ptr->GetEditableSelectionRange(
          &selection_range)) {
    previous_surrounding_text_.clear();
    previous_selection_range_ = gfx::Range::InvalidRange();
    return;
  }

  if (previous_selection_range_ == selection_range &&
      previous_surrounding_text_ == surrounding_text) {
    return;
  }

  previous_selection_range_ = selection_range;
  previous_surrounding_text_ = surrounding_text;

  if (!selection_range.IsValid()) {
    // TODO(nona): Ideally selection_range should not be invalid.
    // TODO(nona): If javascript changes the focus on page loading, even (0,0)
    //             can not be obtained. Need investigation.
    return;
  }

  // Here SetSurroundingText accepts relative position of |surrounding_text|, so
  // we have to convert |selection_range| from node coordinates to
  // |surrounding_text| coordinates.
  if (GetEngine()) {
    // TODO(b/245020074): Handle the case where selection is before the offset.
    const uint32_t offset = text_range.start();
    CHECK_GE(selection_range.start(), offset, base::NotFatalUntil::M163);
    CHECK_GE(selection_range.end(), offset, base::NotFatalUntil::M163);
    const gfx::Range relative_selection_range(selection_range.start() - offset,
                                              selection_range.end() - offset);
    GetEngine()->SetSurroundingText(surrounding_text, relative_selection_range,
                                    offset);
  }
}

void InputMethodAsh::CancelComposition(const TextInputClient* client) {
  if (!IsPasswordOrNoneInputFieldFocused() &&
      IsTextInputClientFocused(client)) {
    ResetContext();
  }
}

bool InputMethodAsh::IsCandidatePopupOpen() const {
  // TODO(yukishiino): Implement this method.
  return false;
}

ui::VirtualKeyboardController* InputMethodAsh::GetVirtualKeyboardController() {
  if (auto* engine = GetEngine()) {
    if (auto* controller = engine->GetVirtualKeyboardController()) {
      return controller;
    }
  }
  return InputMethodBase::GetVirtualKeyboardController();
}

void InputMethodAsh::OnFocus() {
  auto* bridge = IMEBridge::Get();
  if (bridge) {
    bridge->SetInputContextHandler(this);
  }
}

void InputMethodAsh::OnBlur() {
  if (IMEBridge::Get() && IMEBridge::Get()->GetInputContextHandler() == this) {
    IMEBridge::Get()->SetInputContextHandler(nullptr);
  }
}

void InputMethodAsh::OnWillChangeFocusedClient(TextInputClient* focused_before,
                                               TextInputClient* focused) {
  // Discard any buffered commit for `focused_before` before confirming
  // composition so it is not leaked if the new focus target is nullptr,
  // password, or NONE (where `ResetContext()` in `OnDidChangeFocusedClient()`
  // returns early), and so `ConfirmComposition()` does not early-return when
  // only `pending_commit_` is queued.
  pending_commit_ = std::nullopt;
  ConfirmComposition(/* reset_engine */ true);

  // Remove any autocorrect range in the unfocused TextInputClient.
  if (focused_before) {
    focused_before->SetAutocorrectRange(gfx::Range());
  }

  if (GetEngine()) {
    GetEngine()->Blur();
  }
}

void InputMethodAsh::OnDidChangeFocusedClient(TextInputClient* focused_before,
                                              TextInputClient* focused) {
  // Force to update the input type since client's TextInputStateChanged()
  // function might not be called if text input types before the client loses
  // focus and after it acquires focus again are the same.
  UpdateContextFocusState();

  if (GetEngine()) {
    GetEngine()->Focus(GetInputContext());
  }

  OnCaretBoundsChanged(GetTextInputClient());
}

bool InputMethodAsh::SetCompositionRange(
    uint32_t before,
    uint32_t after,
    const std::vector<ui::ImeTextSpan>& text_spans) {
  TextInputClient* client = GetTextInputClient();

  if (IsTextInputTypeNone()) {
    return false;
  }
  typing_session_manager_.Heartbeat();
  // The given range and spans are relative to the current selection.
  gfx::Range range;
  if (!client->GetEditableSelectionRange(&range)) {
    return false;
  }

  const gfx::Range composition_range(
      range.start() >= before ? range.start() - before : 0,
      range.end() + after);

  // Check that the composition range is valid.
  gfx::Range text_range;
  client->GetTextRange(&text_range);
  if (!text_range.Contains(composition_range)) {
    return false;
  }

  return SetComposingRange(composition_range.start(), composition_range.end(),
                           text_spans);
}

bool InputMethodAsh::SetComposingRange(
    uint32_t start,
    uint32_t end,
    const std::vector<ui::ImeTextSpan>& text_spans) {
  TextInputClient* client = GetTextInputClient();

  if (IsTextInputTypeNone()) {
    return false;
  }

  const auto ordered_range = std::minmax(start, end);
  const gfx::Range composition_range(ordered_range.first, ordered_range.second);

  // When `CommitText()` is already buffered for the current key event,
  // `composition_range` is in post-commit coordinates (e.g. an engine replacing
  // a non-empty selection with a shorter commit and setting it as composing).
  // Defer validation until after `pending_commit_` is applied to `client`.
  const bool after_pending_commit =
      IsHandlingKeyEvent() && pending_commit_.has_value();
  if (!after_pending_commit &&
      !CanApplyCompositionRange(*client, composition_range)) {
    return false;
  }

  // Use a default text span that spans across the whole composition range.
  auto non_empty_text_spans =
      !text_spans.empty()
          ? text_spans
          : std::vector<ui::ImeTextSpan>{ui::ImeTextSpan(
                ui::ImeTextSpan::Type::kComposition,
                /*start_offset=*/0, /*end_offset=*/composition_range.length())};

  // If we have pending key events, then delay the operation until
  // |ProcessKeyEventPostIME|. Otherwise, process it immediately.
  if (IsHandlingKeyEvent()) {
    composition_changed_ = true;
    pending_composition_range_ = PendingSetCompositionRange(
        composition_range, non_empty_text_spans, after_pending_commit);
    return true;
  } else {
    const bool result = client->SetCompositionFromExistingText(
        composition_range, non_empty_text_spans);
    if (result) {
      composing_text_ = !composition_range.is_empty();
    }
    return result;
  }
}

gfx::Range InputMethodAsh::GetAutocorrectRange() {
  if (IsTextInputTypeNone()) {
    return gfx::Range();
  }
  return GetTextInputClient()->GetAutocorrectRange();
}

void InputMethodAsh::SetAutocorrectRange(
    const gfx::Range& range,
    SetAutocorrectRangeDoneCallback callback) {
  if (IsTextInputTypeNone()) {
    std::move(callback).Run(false);
    return;
  }

  // If we have pending key events, then delay the operation until
  // |ProcessKeyEventPostIME|. Otherwise, process it immediately.
  if (IsHandlingKeyEvent()) {
    if (pending_autocorrect_range_) {
      std::move(pending_autocorrect_range_->callback).Run(false);
    }

    pending_autocorrect_range_ =
        std::make_unique<InputMethodAsh::PendingAutocorrectRange>(
            range, std::move(callback));
  } else {
    std::move(callback).Run(GetTextInputClient()->SetAutocorrectRange(range));
  }
}

std::optional<ui::GrammarFragment>
InputMethodAsh::GetGrammarFragmentAtCursor() {
  if (IsTextInputTypeNone()) {
    return std::nullopt;
  }
  return GetTextInputClient()->GetGrammarFragmentAtCursor();
}

bool InputMethodAsh::ClearGrammarFragments(const gfx::Range& range) {
  if (IsTextInputTypeNone()) {
    return false;
  }
  return GetTextInputClient()->ClearGrammarFragments(range);
}

bool InputMethodAsh::AddGrammarFragments(
    const std::vector<ui::GrammarFragment>& fragments) {
  if (IsTextInputTypeNone()) {
    return false;
  }
  return GetTextInputClient()->AddGrammarFragments(fragments);
}

void InputMethodAsh::ConfirmComposition(bool reset_engine) {
  base::WeakPtr<TextInputClient> client =
      GetTextInputClient() ? GetTextInputClient()->AsWeakPtr() : nullptr;
  // TODO(b/223075193): Quick fix for the case where we have a pending commit.
  // Without this, confirming composition when no pending composition update is
  // queued would prematurely confirm any existing client composition text and
  // reset `composing_text_` before `MaybeProcessPendingInputMethodResult()`
  // processes `pending_commit_`.
  // Fix this properly by getting rid of the pending mechanism completely.
  if (pending_commit_ && !pending_composition_range_ && !pending_composition_) {
    // Only a pending commit, so confirming the composition is a no-op.
    return;
  }
  if (client && pending_composition_range_) {
    const PendingSetCompositionRange range =
        std::move(*pending_composition_range_);
    pending_composition_range_ = std::nullopt;
    composition_changed_ = false;
    // `SetComposingRange()` already returned true to the engine while a key
    // event was in flight; set `composing_text_` when `range.range` is
    // non-empty even if it is rejected below so `ResetContext()` still resets
    // the engine when `reset_engine` is true.
    if (!range.range.is_empty()) {
      composing_text_ = true;
    }
    if (!(range.after_pending_commit && pending_commit_) &&
        CanApplyCompositionRange(*client, range.range)) {
      const bool result =
          client->SetCompositionFromExistingText(range.range, range.text_spans);
      if (result && range.range.is_empty()) {
        composing_text_ = false;
      }
    }
  }
  // TODO(b/225723475): Similar to the comment above, this is a quick fix to
  // solve the autocorrect issue outlined in the linked bug. This is due to the
  // pending composition being reset before it could be applied to the current
  // text. Again we need to fix this properly by removing the pending mechanism.
  if (client && pending_composition_) {
    const CompositionText composition = std::move(*pending_composition_);
    pending_composition_ = std::nullopt;
    composition_changed_ = false;
    client->SetCompositionText(composition);
  }
  if (client && (client->HasCompositionText() ||
                 client->SupportsAlwaysConfirmComposition())) {
    const size_t characters_committed =
        client->ConfirmCompositionText(/*keep_selection*/ true);
    typing_session_manager_.CommitCharacters(characters_committed);
  }
  std::optional<PendingCommit> pending_commit = std::move(pending_commit_);
  // See https://crbug.com/984472.
  ResetContext(reset_engine);
  // Only restore `pending_commit_` if the target client is still alive and
  // focused; composition callbacks above may have detached or changed the
  // focused client.
  if (client && client.get() == GetTextInputClient()) {
    pending_commit_ = std::move(pending_commit);
  }
}

void InputMethodAsh::ResetContext(bool reset_engine) {
  if (IsPasswordOrNoneInputFieldFocused() || !GetTextInputClient()) {
    return;
  }

  // `SetComposingRange()` does not set `composing_text_` while handling a key
  // event, so also check `pending_composition_range_` when deciding whether the
  // engine needs to be reset.
  const bool was_composing =
      composing_text_ || pending_composition_range_.has_value();

  pending_composition_ = std::nullopt;
  pending_composition_range_ = std::nullopt;
  pending_commit_ = std::nullopt;
  composing_text_ = false;
  composition_changed_ = false;

  if (reset_engine && was_composing && GetEngine()) {
    GetEngine()->Reset();
  }

  character_composer_.Reset();
}

void InputMethodAsh::UpdateContextFocusState() {
  ResetContext();
  OnInputMethodChanged();

  // Propagate the focus event to the candidate window handler which also
  // manages the input method mode indicator.
  IMECandidateWindowHandlerInterface* candidate_window =
      IMEBridge::Get()->GetCandidateWindowHandler();
  if (candidate_window) {
    candidate_window->FocusStateChanged(!IsPasswordOrNoneInputFieldFocused());
  }

  // Propagate focus event to assistive window handler.
  IMEAssistiveWindowHandlerInterface* assistive_window =
      IMEBridge::Get()->GetAssistiveWindowHandler();
  if (assistive_window) {
    assistive_window->FocusStateChanged();
  }

  IMEBridge::Get()->SetCurrentInputContext(GetInputContext());
}

ui::EventDispatchDetails InputMethodAsh::ProcessKeyEventPostIME(
    ui::KeyEvent* event,
    ui::ime::KeyEventHandledState handled_state,
    bool stopped_propagation) {
  bool handled =
      handled_state == ui::ime::KeyEventHandledState::kHandledByIME ||
      handled_state ==
          ui::ime::KeyEventHandledState::kHandledByAssistiveSuggester;

  auto properties =
      event->properties() ? *event->properties() : ui::Event::Properties();
  // Mark whether the key is handled by IME or not.
  ui::SetKeyboardImeFlagProperty(&properties,
                                 handled ? ui::kPropertyKeyboardImeHandledFlag
                                         : ui::kPropertyKeyboardImeIgnoredFlag);
  // Mark whether autorepeat needs to be suppressed.
  if (handled_state ==
      ui::ime::KeyEventHandledState::kNotHandledSuppressAutoRepeat) {
    ui::SetKeyEventSuppressAutoRepeat(properties);
  }
  event->SetProperties(properties);

  TextInputClient* client = GetTextInputClient();
  if (!client) {
    // As ibus works asynchronously, there is a chance that the focused client
    // loses focus before this method gets called.
    return DispatchKeyEventPostIME(event);
  }

  if (event->type() == ui::EventType::kKeyPressed && handled) {
    bool only_dispatch_vkey_processkey =
        (handled_state ==
         ui::ime::KeyEventHandledState::kHandledByAssistiveSuggester);
    ui::EventDispatchDetails dispatch_details =
        ProcessFilteredKeyPressEvent(event, only_dispatch_vkey_processkey);
    if (event->stopped_propagation()) {
      ResetContext();
      return dispatch_details;
    }
  }
  ui::EventDispatchDetails dispatch_details;

  // In case the focus was changed by the key event. The |context_| should have
  // been reset when the focused window changed.
  if (client != GetTextInputClient()) {
    return dispatch_details;
  }

  MaybeProcessPendingInputMethodResult(event, handled);

  // In case the focus was changed when sending input method results to the
  // focused window.
  if (client != GetTextInputClient()) {
    return dispatch_details;
  }

  if (handled) {
    return dispatch_details;  // IME handled the key event. do not forward.
  }

  if (event->type() == ui::EventType::kKeyPressed) {
    return ProcessUnfilteredKeyPressEvent(event);
  }

  if (event->type() == ui::EventType::kKeyReleased) {
    return DispatchKeyEventPostIME(event);
  }
  return dispatch_details;
}

ui::EventDispatchDetails InputMethodAsh::ProcessFilteredKeyPressEvent(
    ui::KeyEvent* event,
    bool only_dispatch_vkey_processkey) {
  if (!only_dispatch_vkey_processkey) {
    if (NeedInsertChar()) {
      return DispatchKeyEventPostIME(event);
    }

    // For dead keys, it is possible to dispatch a fake Process key, but it is
    // better to dispatch the real dead key, as it is more specific and allows
    // apps to have dead key specific behavior.
    // TODO(b/289319217): Investigate if we need to distinguish between a dead
    // key that is handled by the character composer or is handled by the input
    // method.
    if (event->GetDomKey().IsDeadKey()) {
      return DispatchKeyEventPostIME(event);
    }
  }

  ui::KeyEvent fabricated_event(ui::EventType::kKeyPressed, ui::VKEY_PROCESSKEY,
                                event->code(), event->flags(),
                                ui::DomKey::PROCESS, event->time_stamp());
  if (const auto* properties = event->properties()) {
    fabricated_event.SetProperties(*properties);
  }
  ui::EventDispatchDetails dispatch_details =
      DispatchKeyEventPostIME(&fabricated_event);
  if (fabricated_event.stopped_propagation()) {
    event->StopPropagation();
  }
  return dispatch_details;
}

ui::EventDispatchDetails InputMethodAsh::ProcessUnfilteredKeyPressEvent(
    ui::KeyEvent* event) {
  TextInputClient* prev_client = GetTextInputClient();
  ui::EventDispatchDetails details = DispatchKeyEventPostIME(event);
  if (event->stopped_propagation()) {
    ResetContext();
    return details;
  }

  // We shouldn't dispatch the character anymore if the key event dispatch
  // caused focus change. For example, in the following scenario,
  // 1. visit a web page which has a <textarea>.
  // 2. click Omnibox.
  // 3. enable Korean IME, press A, then press Tab to move the focus to the web
  //    page.
  // We should return here not to send the Tab key event to RWHV.
  TextInputClient* client = GetTextInputClient();
  if (!client || client != prev_client) {
    return details;
  }

  // If a key event was not filtered by |context_| and |character_composer_|,
  // then it means the key event didn't generate any result text. So we need
  // to send corresponding character to the focused text input client.
  if (event->GetCharacter()) {
    client->InsertChar(*event);
    typing_session_manager_.CommitCharacters(1);
  }
  return details;
}

void InputMethodAsh::MaybeProcessPendingInputMethodResult(ui::KeyEvent* event,
                                                          bool handled) {
  TextInputClient* raw_client = GetTextInputClient();
  CHECK(raw_client, base::NotFatalUntil::M163);
  const base::WeakPtr<TextInputClient> client = raw_client->AsWeakPtr();

  // When `pending_composition_range_` was queued before `pending_commit_` (so
  // its offsets are in pre-commit coordinates), check whether it covers any
  // active selection before `pending_commit_` below replaces and collapses the
  // selection. When it was queued after `pending_commit_`, its offsets are in
  // post-commit coordinates and are validated below after `pending_commit_`
  // runs.
  bool can_apply_pending_composition_range =
      !pending_composition_range_ ||
      pending_composition_range_->after_pending_commit ||
      CanApplyCompositionRange(*client, pending_composition_range_->range);

  // `NeedInsertChar()` inspects `pending_commit_`, so evaluate it before moving
  // `pending_commit_` out so re-entrant focus changes during commit cannot
  // invalidate it.
  const bool need_insert_char = pending_commit_ && handled && NeedInsertChar();
  const std::optional<PendingCommit> pending_commit =
      std::exchange(pending_commit_, std::nullopt);
  std::unique_ptr<PendingAutocorrectRange> pending_autocorrect_range =
      std::move(pending_autocorrect_range_);
  if (pending_commit) {
    size_t chars_committed = 0;
    if (need_insert_char) {
      for (const auto& ch : pending_commit->text) {
        if (!IsTextInputClientValid(client)) {
          break;
        }
        ui::KeyEvent ch_event(ui::EventType::kKeyPressed, ui::VKEY_UNKNOWN,
                              ui::EF_NONE);
        ch_event.set_character(ch);
        ui::SetKeyboardImeFlags(&ch_event, ui::kPropertyKeyboardImeHandledFlag);
        client->InsertChar(ch_event);
        ++chars_committed;
      }
    } else if (pending_commit->text.empty()) {
      client->InsertText(
          u"", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      if (IsTextInputClientValid(client)) {
        composing_text_ = false;
      }
    } else {
      // Split the commit into two separate commits, one for the substring
      // before the cursor and one for the substring after.
      const std::u16string before_cursor =
          pending_commit->text.substr(0, pending_commit->cursor);
      if (!before_cursor.empty()) {
        client->InsertText(
            before_cursor,
            TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
        chars_committed += before_cursor.length();
      }
      if (IsTextInputClientValid(client)) {
        const std::u16string after_cursor =
            pending_commit->text.substr(pending_commit->cursor);
        if (!after_cursor.empty()) {
          client->InsertText(
              after_cursor,
              TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
          chars_committed += after_cursor.length();
        }
      }
      if (IsTextInputClientValid(client)) {
        composing_text_ = false;
      }
    }
    typing_session_manager_.CommitCharacters(chars_committed);

    // Validate `pending_composition_range_` against the post-commit selection:
    // either its offsets were in post-commit coordinates
    // (`after_pending_commit`) or `InsertChar()` / `InsertText()` above may
    // have synchronously created a new non-empty selection on `client` (e.g.
    // omnibox inline autocompletion via `OnAfterUserAction()`).
    if (IsTextInputClientValid(client) && can_apply_pending_composition_range &&
        pending_composition_range_) {
      can_apply_pending_composition_range =
          CanApplyCompositionRange(*client, pending_composition_range_->range);
    }
  }

  // TODO(crbug.com/40623107): Refactor this code to be clearer and less
  // error-prone.
  if (IsTextInputClientValid(client) && composition_changed_ &&
      !IsTextInputTypeNone()) {
    const std::optional<PendingSetCompositionRange> pending_composition_range =
        std::exchange(pending_composition_range_, std::nullopt);
    if (pending_composition_range) {
      if (can_apply_pending_composition_range) {
        const bool applied = client->SetCompositionFromExistingText(
            pending_composition_range->range,
            pending_composition_range->text_spans);
        if (IsTextInputClientValid(client) && applied) {
          // `SetComposingRange()` defers updating `composing_text_` while a key
          // event is in flight; update it once the deferred range is applied so
          // subsequent `NeedInsertChar()` and `ResetContext()` checks reflect
          // whether composition is active.
          composing_text_ = !pending_composition_range->range.is_empty();
        }
      } else if (!pending_composition_ && GetEngine()) {
        // `SetComposingRange()` already returned true to the engine while the
        // key event was in flight. Reset the engine when rejecting the deferred
        // range so it does not keep stale composing state and send a later
        // update that replaces the active selection with stale text.
        GetEngine()->Reset();
      }
    }
    if (IsTextInputClientValid(client)) {
      if (const std::optional<CompositionText> pending_composition =
              std::exchange(pending_composition_, std::nullopt)) {
        composing_text_ = true;
        client->SetCompositionText(*pending_composition);
      } else if (!pending_commit && !pending_composition_range) {
        client->ClearCompositionText();
      }
    }
  }

  if (pending_autocorrect_range) {
    const bool result =
        IsTextInputClientValid(client)
            ? client->SetAutocorrectRange(pending_autocorrect_range->range)
            : false;
    std::move(pending_autocorrect_range->callback).Run(result);
  }

  // We should not clear composition text here, as it may belong to the next
  // composition session. Avoid clobbering state queued for a newly focused
  // editable client (whose OnDidChangeFocusedClient() already ran
  // ResetContext()), while still clearing stale state if `client` stayed
  // focused or ResetContext() returned early for nullptr/NONE/PASSWORD.
  if (IsTextInputClientValid(client) || IsPasswordOrNoneInputFieldFocused()) {
    pending_composition_ = std::nullopt;
    pending_composition_range_.reset();
    composition_changed_ = false;
  }
}

bool InputMethodAsh::NeedInsertChar() const {
  return GetTextInputClient() &&
         (IsTextInputTypeNone() || (!composing_text_ && pending_commit_ &&
                                    pending_commit_->text.length() == 1 &&
                                    pending_commit_->cursor == 1));
}

bool InputMethodAsh::HasInputMethodResult() const {
  return pending_commit_ || composition_changed_;
}

void InputMethodAsh::CommitText(
    const std::u16string& text,
    TextInputClient::InsertTextCursorBehavior cursor_behavior) {
  // We need to receive input method result even if the text input type is
  // `ui::TEXT_INPUT_TYPE_NONE`, to make sure we can always send correct
  // character for each key event to the focused text input client.
  if (!GetTextInputClient()) {
    return;
  }

  if (!GetTextInputClient()->CanComposeInline()) {
    // Hides the candidate window for preedit text.
    UpdateCompositionText(CompositionText(), 0, false);
  }

  // Append the text to the buffer, because commit signal might be fired
  // multiple times when processing a key event.
  if (!pending_commit_) {
    pending_commit_ = PendingCommit();
  }
  pending_commit_->text.insert(pending_commit_->cursor, text);
  if (cursor_behavior ==
      TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText) {
    pending_commit_->cursor += text.length();
  }

  // If we are not handling key event, do not bother sending text result if the
  // focused text input client does not support text input.
  if (!IsHandlingKeyEvent() && !IsTextInputTypeNone()) {
    const base::WeakPtr<TextInputClient> prev_client =
        GetTextInputClient() ? GetTextInputClient()->AsWeakPtr() : nullptr;
    if (!SendFakeProcessKeyEvent(true)) {
      TextInputClient* const client = GetTextInputClient();
      if (client && client == prev_client.get()) {
        client->InsertText(text, cursor_behavior);
        typing_session_manager_.CommitCharacters(text.length());
      }
    }
    SendFakeProcessKeyEvent(false);
    pending_commit_ = std::nullopt;
  }
}

void InputMethodAsh::UpdateCompositionText(const CompositionText& text,
                                           uint32_t cursor_pos,
                                           bool visible) {
  if (IsTextInputTypeNone()) {
    return;
  }

  if (!GetTextInputClient()->CanComposeInline()) {
    IMECandidateWindowHandlerInterface* candidate_window =
        IMEBridge::Get()->GetCandidateWindowHandler();
    if (candidate_window) {
      candidate_window->UpdatePreeditText(text.text, cursor_pos, visible);
    }
  }

  // |visible| argument is very confusing. For example, what's the correct
  // behavior when:
  // 1. OnUpdatePreeditText() is called with a text and visible == false, then
  // 2. OnShowPreeditText() is called afterwards.
  //
  // If it's only for clearing the current preedit text, then why not just use
  // OnHidePreeditText()?
  if (!visible) {
    HidePreeditText();
    return;
  }

  pending_composition_ = ExtractCompositionText(text, cursor_pos);
  composition_changed_ = true;

  // In case OnShowPreeditText() is not called.
  if (pending_composition_->text.length()) {
    composing_text_ = true;
  }

  if (!IsHandlingKeyEvent()) {
    // If we receive a composition text without pending key event, then we need
    // to send it to the focused text input client directly.
    const base::WeakPtr<TextInputClient> prev_client =
        GetTextInputClient() ? GetTextInputClient()->AsWeakPtr() : nullptr;
    if (!SendFakeProcessKeyEvent(true)) {
      TextInputClient* const client = GetTextInputClient();
      if (client && client == prev_client.get() && pending_composition_) {
        client->SetCompositionText(*pending_composition_);
      }
    }
    SendFakeProcessKeyEvent(false);
    composition_changed_ = false;
    pending_composition_ = std::nullopt;
  }
}

void InputMethodAsh::HidePreeditText() {
  if (IsTextInputTypeNone()) {
    return;
  }

  // Intentionally leaves |composing_text_| unchanged.
  composition_changed_ = true;
  pending_composition_ = std::nullopt;

  if (!IsHandlingKeyEvent()) {
    const base::WeakPtr<TextInputClient> prev_client =
        GetTextInputClient() ? GetTextInputClient()->AsWeakPtr() : nullptr;
    if (prev_client && prev_client->HasCompositionText()) {
      if (!SendFakeProcessKeyEvent(true)) {
        TextInputClient* const client = GetTextInputClient();
        if (client && client == prev_client.get()) {
          client->ClearCompositionText();
        }
      }
      SendFakeProcessKeyEvent(false);
    }
    composition_changed_ = false;
  }
}

TextInputMethod::InputContext InputMethodAsh::GetInputContext() const {
  TextInputClient* client = GetTextInputClient();
  if (!client) {
    return TextInputMethod::InputContext(ui::TEXT_INPUT_TYPE_NONE);
  }

  ui::TextInputType input_type = client->GetTextInputType();
  const int flags = client->GetTextInputFlags();
  if (flags & ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD ||
      flags & ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD) {
    input_type = ui::TEXT_INPUT_TYPE_PASSWORD;
  }

  TextInputMethod::InputContext input_context(input_type);
  input_context.mode = client->GetTextInputMode();
  input_context.autocompletion_mode =
      ConvertTextInputFlagToEnum<AutocompletionMode>(
          flags, ui::TEXT_INPUT_FLAG_AUTOCOMPLETE_ON,
          ui::TEXT_INPUT_FLAG_AUTOCOMPLETE_OFF);
  input_context.autocorrection_mode =
      ConvertTextInputFlagToEnum<AutocorrectionMode>(
          flags, ui::TEXT_INPUT_FLAG_AUTOCORRECT_ON,
          ui::TEXT_INPUT_FLAG_AUTOCORRECT_OFF);
  input_context.autocapitalization_mode = ConvertAutocapitalizationMode(flags);
  input_context.spellcheck_mode = ConvertTextInputFlagToEnum<SpellcheckMode>(
      flags, ui::TEXT_INPUT_FLAG_SPELLCHECK_ON,
      ui::TEXT_INPUT_FLAG_SPELLCHECK_OFF);
  input_context.focus_reason = client->GetFocusReason();
  input_context.personalization_mode = client->ShouldDoLearning()
                                           ? PersonalizationMode::kEnabled
                                           : PersonalizationMode::kDisabled;
  return input_context;
}

void InputMethodAsh::SendKeyEvent(ui::KeyEvent* event) {
  ui::EventDispatchDetails details = DispatchKeyEvent(event);
  CHECK(!details.dispatcher_destroyed, base::NotFatalUntil::M163);
}

SurroundingTextInfo InputMethodAsh::GetSurroundingTextInfo() {
  if (IsPasswordOrNoneInputFieldFocused()) {
    return SurroundingTextInfo();
  }

  gfx::Range text_range;
  SurroundingTextInfo info;
  TextInputClient* client = GetTextInputClient();
  if (!client || !client->GetTextRange(&text_range) ||
      !client->GetTextFromRange(text_range, &info.surrounding_text) ||
      !client->GetEditableSelectionRange(&info.selection_range)) {
    return SurroundingTextInfo();
  }
  // Makes the |selection_range| be relative to the |surrounding_text|.
  info.selection_range.set_start(info.selection_range.start() -
                                 text_range.start());
  info.selection_range.set_end(info.selection_range.end() - text_range.start());
  info.offset = text_range.start();
  return info;
}

void InputMethodAsh::DeleteSurroundingText(uint32_t num_char16s_before_cursor,
                                           uint32_t num_char16s_after_cursor) {
  if (!GetTextInputClient()) {
    return;
  }

  if (GetTextInputClient()->HasCompositionText()) {
    return;
  }

  GetTextInputClient()->ExtendSelectionAndDelete(num_char16s_before_cursor,
                                                 num_char16s_after_cursor);
}

void InputMethodAsh::ReplaceSurroundingText(
    uint32_t length_before_selection,
    uint32_t length_after_selection,
    std::u16string_view replacement_text) {
  if (!GetTextInputClient()) {
    return;
  }

  GetTextInputClient()->ExtendSelectionAndReplace(
      length_before_selection, length_after_selection, replacement_text);
}

bool InputMethodAsh::ExecuteCharacterComposer(const ui::KeyEvent& event) {
  if (!character_composer_.FilterKeyPress(event)) {
    return false;
  }

  // `ui::CharacterComposer` consumed the key event. Update the composition
  // text.
  CompositionText preedit;
  preedit.text = character_composer_.preedit_string();
  UpdateCompositionText(preedit, preedit.text.size(), !preedit.text.empty());
  const std::u16string& commit_text = character_composer_.composed_character();
  if (!commit_text.empty()) {
    CommitText(commit_text,
               TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  }
  return true;
}

CompositionText InputMethodAsh::ExtractCompositionText(
    const CompositionText& text,
    uint32_t cursor_position) const {
  CompositionText composition;
  composition.text = text.text;

  if (composition.text.empty()) {
    return composition;
  }

  // ibus uses character index for cursor position and attribute range, but we
  // use char16 offset for them. So we need to do conversion here.
  std::vector<size_t> char16_offsets;
  size_t length = composition.text.length();
  for (base::i18n::UTF16CharIterator char_iterator(composition.text);
       !char_iterator.end(); char_iterator.Advance()) {
    char16_offsets.push_back(char_iterator.array_pos());
  }

  // The text length in Unicode characters.
  auto char_length = static_cast<uint32_t>(char16_offsets.size());
  // Make sure we can convert the value of |char_length| as well.
  char16_offsets.push_back(length);

  size_t cursor_offset = char16_offsets[std::min(char_length, cursor_position)];

  composition.selection = gfx::Range(cursor_offset);

  const ui::ImeTextSpans text_ime_text_spans = text.ime_text_spans;
  if (!text_ime_text_spans.empty()) {
    for (const auto& text_ime_text_span : text_ime_text_spans) {
      const uint32_t start = text_ime_text_span.start_offset;
      const uint32_t end = text_ime_text_span.end_offset;
      if (start >= end || end >= char16_offsets.size()) {
        LOG(ERROR) << "IME composition invalid bounds.";
        continue;
      }
      ui::ImeTextSpan ime_text_span(ui::ImeTextSpan::Type::kComposition,
                                    char16_offsets[start], char16_offsets[end],
                                    text_ime_text_span.thickness,
                                    ui::ImeTextSpan::UnderlineStyle::kSolid,
                                    text_ime_text_span.background_color);
      ime_text_span.underline_color = text_ime_text_span.underline_color;
      composition.ime_text_spans.push_back(ime_text_span);
    }
  }

  CHECK(text.selection.start() <= text.selection.end(),
        base::NotFatalUntil::M163);
  CHECK(text.selection.end() <= char_length, base::NotFatalUntil::M163);
  if (text.selection.start() < text.selection.end()) {
    const size_t start =
        std::min(text.selection.start(), static_cast<size_t>(char_length));
    const size_t end =
        std::min(text.selection.end(), static_cast<size_t>(char_length));
    ui::ImeTextSpan ime_text_span(
        ui::ImeTextSpan::Type::kComposition, char16_offsets[start],
        char16_offsets[end], ui::ImeTextSpan::Thickness::kThick,
        ui::ImeTextSpan::UnderlineStyle::kSolid, SK_ColorTRANSPARENT);
    composition.ime_text_spans.push_back(ime_text_span);

    // If the cursor is at start or end of this ime_text_span, then we treat
    // it as the selection range as well, but make sure to set the cursor
    // position to the selection end.
    if (ime_text_span.start_offset == cursor_offset) {
      composition.selection.set_start(ime_text_span.end_offset);
      composition.selection.set_end(cursor_offset);
    } else if (ime_text_span.end_offset == cursor_offset) {
      composition.selection.set_start(ime_text_span.start_offset);
      composition.selection.set_end(cursor_offset);
    }
  }

  // Use a thin underline with text color by default.
  if (composition.ime_text_spans.empty()) {
    composition.ime_text_spans.push_back(ui::ImeTextSpan(
        ui::ImeTextSpan::Type::kComposition, 0, length,
        ui::ImeTextSpan::Thickness::kThin,
        ui::ImeTextSpan::UnderlineStyle::kSolid, SK_ColorTRANSPARENT));
  }

  return composition;
}

bool InputMethodAsh::IsPasswordOrNoneInputFieldFocused() {
  ui::TextInputType type = GetTextInputType();
  return type == ui::TEXT_INPUT_TYPE_NONE ||
         type == ui::TEXT_INPUT_TYPE_PASSWORD;
}

bool InputMethodAsh::IsTextInputClientValid(
    const base::WeakPtr<TextInputClient>& client) const {
  return client && client.get() == GetTextInputClient();
}

bool InputMethodAsh::HasCompositionText() {
  TextInputClient* client = GetTextInputClient();
  return client && client->HasCompositionText();
}

ukm::SourceId InputMethodAsh::GetClientSourceForMetrics() {
  TextInputClient* client = GetTextInputClient();
  return client ? client->GetClientSourceForMetrics() : ukm::kInvalidSourceId;
}

ui::InputMethod* InputMethodAsh::GetInputMethod() {
  return this;
}

bool InputMethodAsh::SendFakeProcessKeyEvent(bool pressed) const {
  ui::KeyEvent evt(
      pressed ? ui::EventType::kKeyPressed : ui::EventType::kKeyReleased,
      pressed ? ui::VKEY_PROCESSKEY : ui::VKEY_UNKNOWN,
      ui::EF_IME_FABRICATED_KEY);
  ui::SetKeyboardImeFlags(&evt, ui::kPropertyKeyboardImeHandledFlag);

  std::ignore = DispatchKeyEventPostIME(&evt);
  return evt.stopped_propagation();
}

}  // namespace ash
