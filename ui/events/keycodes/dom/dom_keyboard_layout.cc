// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/keycodes/dom/dom_keyboard_layout.h"

#include <array>
#include <cstdint>
#include <string>

#include "base/containers/flat_map.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"

namespace ui {

// Mapping from Unicode combining characters to corresponding printable
// character.
struct CombiningKeyMapping {
  uint32_t combining;
  uint32_t printable;
};
constexpr auto kCombiningKeyMapping = std::to_array<CombiningKeyMapping>({
    {0x0300, 0x0060},  // Grave
    {0x0301, 0x0027},  // Acute
    {0x0302, 0x005e},  // Circumflex
    {0x0303, 0x007e},  // Tilde
    {0x0308, 0x00a8},  // Diaeresis
});

DomKeyboardLayout::DomKeyboardLayout() = default;

DomKeyboardLayout::~DomKeyboardLayout() = default;

void DomKeyboardLayout::AddKeyMapping(DomCode code, uint32_t unicode) {
  layout_.emplace(code, unicode);
}

base::flat_map<std::string, std::string> DomKeyboardLayout::GetMap() const {
  auto dom_map = base::flat_map<std::string, std::string>();
  for (const ui::DomCode dom_code : ui::kWritingSystemKeyDomCodes) {
    auto it = layout_.find(dom_code);
    if (it == layout_.end()) {
      continue;
    }
    uint32_t unicode = it->second;

    // Map combining accents into the corresponding printable character.
    if (unicode >= 0x0300 && unicode <= 0x036f) {
      uint32_t printable = 0;
      for (auto mapping : kCombiningKeyMapping) {
        if (mapping.combining == unicode) {
          printable = mapping.printable;
          break;
        }
      }
      unicode = printable;
    }

    if (unicode == 0) {
      continue;
    }

    std::string key_str;
    // Special handling for the Japanese BACKQUOTE, which is an IME key used
    // to switch between half-width and full-width mode.
    if (unicode == kHankakuZenkakuPlaceholder) {
      // 半角/全角 = hankaku/zenkaku = halfwidth/fullwidth
      key_str = "\u534a\u89d2/\u5168\u89d2";
    } else {
      if (unicode > 0x10FFFFu ||
          !base::IsValidCodepoint(static_cast<base_icu::UChar32>(unicode))) {
        continue;
      }
      base::WriteUnicodeCharacter(static_cast<base_icu::UChar32>(unicode),
                                  &key_str);
    }
    dom_map.emplace(KeycodeConverter::DomCodeToCodeString(dom_code), key_str);
  }
  return dom_map;
}

bool DomKeyboardLayout::IsAsciiCapable() const {
  auto it = layout_.find(DomCode::US_A);
  return it != layout_.end() && it->second >= 'a' && it->second <= 'z';
}

}  // namespace ui
