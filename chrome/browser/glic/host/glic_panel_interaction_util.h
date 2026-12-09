// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_PANEL_INTERACTION_UTIL_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_PANEL_INTERACTION_UTIL_H_

#include "ui/events/keycodes/keyboard_codes.h"

namespace blink {
class WebInputEvent;
}  // namespace blink

namespace glic {

// Normalized keyboard event metadata used to decide whether a key press counts
// as direct user interaction with the Glic panel.
struct PanelKeyEventInfo {
  ui::KeyboardCode key_code = ui::VKEY_UNKNOWN;
  bool is_browser_shortcut = false;
  bool has_ctrl = false;
  bool has_alt = false;
  bool has_meta = false;
  bool has_shift = false;
  bool has_altgr = false;
};

// Returns true when `key_event` represents direct user interaction with the
// Glic panel rather than a bare modifier key, focus/dismissal key, or browser
// keyboard shortcut (such as Ctrl/Cmd+T while an auto-opened panel has focus).
bool IsDirectPanelKeyInteraction(const PanelKeyEventInfo& key_event);

// Returns true when `event` represents direct user interaction with a Glic
// WebContents (guest or overlay).
bool IsDirectPanelInteractionEvent(const blink::WebInputEvent& event);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_PANEL_INTERACTION_UTIL_H_
