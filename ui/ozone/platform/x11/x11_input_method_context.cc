// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/x11/x11_input_method_context.h"

#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/ime_text_span.h"
#include "ui/events/event.h"
#include "ui/gfx/range/range.h"

namespace ui {

X11InputMethodContext::X11InputMethodContext(
    LinuxInputMethodContextDelegate* delegate)
    : delegate_(delegate),
      character_composer_(
          CharacterComposer::PreeditStringMode::kAlwaysEnabled) {}

X11InputMethodContext::~X11InputMethodContext() = default;

bool X11InputMethodContext::DispatchKeyEvent(const KeyEvent& key_event) {
  if (key_event.type() != EventType::kKeyPressed ||
      !character_composer_.FilterKeyPress(key_event)) {
    return false;
  }

  CompositionText preedit;
  preedit.text = character_composer_.preedit_string();
  const size_t length = preedit.text.size();
  preedit.selection = gfx::Range(length);
  preedit.ime_text_spans.emplace_back(
      ImeTextSpan::Type::kComposition, 0, length, ImeTextSpan::Thickness::kThin,
      ImeTextSpan::UnderlineStyle::kSolid, SK_ColorTRANSPARENT);
  delegate_->OnPreeditChanged(preedit);

  const std::u16string& composed = character_composer_.composed_character();
  if (!composed.empty()) {
    delegate_->OnCommit(composed);
  }
  return true;
}

bool X11InputMethodContext::IsPeekKeyEvent(const KeyEvent& key_event) {
  return false;
}

void X11InputMethodContext::SetCursorLocation(const gfx::Rect& rect) {}

void X11InputMethodContext::SetSurroundingText(
    const std::u16string& text,
    const gfx::Range& text_range,
    const gfx::Range& composition_range,
    const gfx::Range& selection_range) {}

void X11InputMethodContext::Reset() {
  character_composer_.Reset();
}

void X11InputMethodContext::UpdateFocus(
    bool has_client,
    TextInputType old_type,
    const TextInputClientAttributes& new_client_attributes,
    TextInputClient::FocusReason reason) {}

VirtualKeyboardController*
X11InputMethodContext::GetVirtualKeyboardController() {
  return nullptr;
}

}  // namespace ui
