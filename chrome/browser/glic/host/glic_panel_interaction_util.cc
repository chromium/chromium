// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_panel_interaction_util.h"

#include "build/build_config.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"

namespace glic {

bool IsDirectPanelKeyInteraction(const PanelKeyEventInfo& key_event) {
  // Allow keyboard paste into the panel (Ctrl+V / Cmd+V, plain-text paste
  // chords, or a dedicated Paste key) even when the platform marks it as a
  // browser shortcut (such as Cmd+V / IDC_PASTE on macOS).
  if (key_event.key_code == ui::VKEY_PASTE) {
    return true;
  }
  if (key_event.key_code == ui::VKEY_V) {
#if BUILDFLAG(IS_MAC)
    const bool is_paste_chord = key_event.has_meta && !key_event.has_ctrl &&
                                (!key_event.has_alt || key_event.has_shift);
#else
    const bool is_paste_chord =
        key_event.has_ctrl && !key_event.has_meta && !key_event.has_alt;
#endif
    if (is_paste_chord) {
      return true;
    }
  }

  if (key_event.is_browser_shortcut) {
    return false;
  }
  switch (key_event.key_code) {
    case ui::VKEY_SHIFT:
    case ui::VKEY_LSHIFT:
    case ui::VKEY_RSHIFT:
    case ui::VKEY_CONTROL:
    case ui::VKEY_LCONTROL:
    case ui::VKEY_RCONTROL:
    case ui::VKEY_MENU:
    case ui::VKEY_LMENU:
    case ui::VKEY_RMENU:
    case ui::VKEY_LWIN:
    case ui::VKEY_RWIN:
    case ui::VKEY_ALTGR:
    case ui::VKEY_CAPITAL:
    case ui::VKEY_NUMLOCK:
    case ui::VKEY_SCROLL:
    case ui::VKEY_ESCAPE:
    case ui::VKEY_TAB:
    case ui::VKEY_F6:
      return false;
    default:
      break;
  }
#if BUILDFLAG(IS_MAC)
  // On macOS, Option maps strictly to kAltKey (never kAltGrKey) and is used
  // for composed characters (e.g. Option+3, Option+e) and word editing (e.g.
  // Option+Backspace). Registered accelerators are already filtered above via
  // `is_browser_shortcut`.
  const bool has_shortcut_modifier = key_event.has_ctrl || key_event.has_meta;
#else
  const bool has_shortcut_modifier =
      (key_event.has_ctrl || key_event.has_alt || key_event.has_meta) &&
      !key_event.has_altgr;
#endif
  if (has_shortcut_modifier) {
    return false;
  }
  return true;
}

bool IsDirectPanelInteractionEvent(const blink::WebInputEvent& event) {
  if (!blink::WebInputEvent::IsKeyboardEventType(event.GetType())) {
    return true;
  }

  const auto& key_event = static_cast<const blink::WebKeyboardEvent&>(event);
  const int modifiers = key_event.GetModifiers();
  return IsDirectPanelKeyInteraction({
      .key_code = static_cast<ui::KeyboardCode>(key_event.windows_key_code),
      .is_browser_shortcut = key_event.is_browser_shortcut,
      .has_ctrl = (modifiers & blink::WebInputEvent::kControlKey) != 0,
      .has_alt = (modifiers & blink::WebInputEvent::kAltKey) != 0,
      .has_meta = (modifiers & blink::WebInputEvent::kMetaKey) != 0,
      .has_shift = (modifiers & blink::WebInputEvent::kShiftKey) != 0,
      .has_altgr = (modifiers & blink::WebInputEvent::kAltGrKey) != 0,
  });
}

}  // namespace glic
