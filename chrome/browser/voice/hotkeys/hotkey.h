// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_H_
#define CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_H_

#include "ui/base/accelerators/accelerator.h"
#include "ui/events/keycodes/dom/dom_code.h"

namespace ui {
class KeyEvent;
}  // namespace ui

namespace voice {

// A hotkey of a voice feature: either a chord of modifiers and a key, such as
// Ctrl+Shift+D, or a single key pressed by itself, such as Right Ctrl or F13.
//
// A modifier pressed by itself (see IsModifierOnly()) is also part of other
// shortcuts, so it can't be registered as an accelerator and is observed
// instead.
class Hotkey {
 public:
  // Creates an empty hotkey.
  Hotkey();
  Hotkey(const Hotkey&);
  Hotkey& operator=(const Hotkey&);
  ~Hotkey();

  // Returns a chord hotkey for `accelerator`, or an empty hotkey if
  // `accelerator` is empty.
  static Hotkey FromAccelerator(const ui::Accelerator& accelerator);

  // Returns a single-key hotkey for the key at `code`, which must not be
  // ui::DomCode::NONE.
  static Hotkey FromSingleKey(ui::DomCode code);

  bool IsEmpty() const;

  bool is_single_key() const { return code_ != ui::DomCode::NONE; }

  // Whether this is a single key that is itself a modifier, e.g. Right Ctrl.
  bool IsModifierOnly() const;

  // The accelerator to register for the hotkey: the chord, or a single
  // non-modifier key with no modifiers. Empty for modifier-only and empty
  // hotkeys.
  const ui::Accelerator& accelerator() const { return accelerator_; }

  // The physical key of a single-key hotkey, or ui::DomCode::NONE for chords.
  ui::DomCode code() const { return code_; }

  // Returns whether `event` is for a key of the hotkey: its main key or one
  // of its modifiers for a chord, or its key for a single key.
  bool IsHotkeyKey(const ui::KeyEvent& event) const;

  friend bool operator==(const Hotkey&, const Hotkey&) = default;

 private:
  Hotkey(const ui::Accelerator& accelerator, ui::DomCode code);

  ui::Accelerator accelerator_;
  ui::DomCode code_ = ui::DomCode::NONE;
};

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_H_
