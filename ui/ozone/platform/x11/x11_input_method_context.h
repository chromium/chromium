// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_X11_X11_INPUT_METHOD_CONTEXT_H_
#define UI_OZONE_PLATFORM_X11_X11_INPUT_METHOD_CONTEXT_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "ui/base/ime/character_composer.h"
#include "ui/base/ime/linux/linux_input_method_context.h"

namespace ui {

// Input method context used on X11 when the toolkit (e.g. GTK) does not
// provide one. It handles dead keys and compose sequences with
// CharacterComposer.
class X11InputMethodContext : public LinuxInputMethodContext {
 public:
  explicit X11InputMethodContext(LinuxInputMethodContextDelegate* delegate);
  X11InputMethodContext(const X11InputMethodContext&) = delete;
  X11InputMethodContext& operator=(const X11InputMethodContext&) = delete;
  ~X11InputMethodContext() override;

  // LinuxInputMethodContext:
  bool DispatchKeyEvent(const KeyEvent& key_event) override;
  bool IsPeekKeyEvent(const KeyEvent& key_event) override;
  void SetCursorLocation(const gfx::Rect& rect) override;
  void SetSurroundingText(const std::u16string& text,
                          const gfx::Range& text_range,
                          const gfx::Range& composition_range,
                          const gfx::Range& selection_range) override;
  void Reset() override;
  void UpdateFocus(bool has_client,
                   TextInputType old_type,
                   const TextInputClientAttributes& new_client_attributes,
                   TextInputClient::FocusReason reason) override;
  VirtualKeyboardController* GetVirtualKeyboardController() override;

 private:
  const raw_ptr<LinuxInputMethodContextDelegate> delegate_;
  CharacterComposer character_composer_;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_X11_X11_INPUT_METHOD_CONTEXT_H_
