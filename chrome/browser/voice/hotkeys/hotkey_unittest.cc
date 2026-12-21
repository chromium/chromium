// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/hotkey.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"

namespace voice {
namespace {

ui::KeyEvent KeyPress(ui::KeyboardCode key_code,
                      ui::DomCode code = ui::DomCode::NONE) {
  return ui::KeyEvent(ui::EventType::kKeyPressed, key_code, code, ui::EF_NONE);
}

TEST(VoiceHotkeyTest, DefaultIsEmpty) {
  EXPECT_TRUE(Hotkey().IsEmpty());
  EXPECT_TRUE(Hotkey::FromAccelerator(ui::Accelerator()).IsEmpty());
}

TEST(VoiceHotkeyTest, Chord) {
  const ui::Accelerator accelerator(ui::VKEY_D,
                                    ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  const Hotkey hotkey = Hotkey::FromAccelerator(accelerator);
  EXPECT_FALSE(hotkey.IsEmpty());
  EXPECT_FALSE(hotkey.is_single_key());
  EXPECT_FALSE(hotkey.IsModifierOnly());
  EXPECT_EQ(hotkey.accelerator(), accelerator);
  EXPECT_EQ(hotkey.code(), ui::DomCode::NONE);
}

TEST(VoiceHotkeyTest, ModifierOnlySingleKey) {
  const Hotkey hotkey = Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT);
  EXPECT_FALSE(hotkey.IsEmpty());
  EXPECT_TRUE(hotkey.is_single_key());
  EXPECT_TRUE(hotkey.IsModifierOnly());
  // Can't be registered as an accelerator.
  EXPECT_TRUE(hotkey.accelerator().IsEmpty());
  EXPECT_EQ(hotkey.code(), ui::DomCode::CONTROL_RIGHT);
}

TEST(VoiceHotkeyTest, NonModifierSingleKey) {
  const Hotkey hotkey = Hotkey::FromSingleKey(ui::DomCode::F13);
  EXPECT_TRUE(hotkey.is_single_key());
  EXPECT_FALSE(hotkey.IsModifierOnly());
  EXPECT_EQ(hotkey.accelerator(), ui::Accelerator(ui::VKEY_F13, ui::EF_NONE));
}

TEST(VoiceHotkeyTest, Equality) {
  const ui::Accelerator accelerator(ui::VKEY_D, ui::EF_CONTROL_DOWN);
  EXPECT_EQ(Hotkey::FromAccelerator(accelerator),
            Hotkey::FromAccelerator(accelerator));
  EXPECT_EQ(Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT),
            Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT));
  EXPECT_FALSE(Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT) ==
               Hotkey::FromSingleKey(ui::DomCode::CONTROL_LEFT));
  EXPECT_FALSE(Hotkey::FromAccelerator(accelerator) ==
               Hotkey::FromSingleKey(ui::DomCode::CONTROL_LEFT));
}

TEST(VoiceHotkeyTest, ChordMatchesMainKeyAndModifiers) {
  const Hotkey hotkey = Hotkey::FromAccelerator(
      ui::Accelerator(ui::VKEY_SPACE, ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN));
  for (ui::KeyboardCode key_code :
       {ui::VKEY_SPACE, ui::VKEY_MENU, ui::VKEY_LMENU, ui::VKEY_RMENU,
        ui::VKEY_SHIFT, ui::VKEY_LSHIFT, ui::VKEY_RSHIFT}) {
    EXPECT_TRUE(hotkey.IsHotkeyKey(KeyPress(key_code))) << key_code;
  }
  EXPECT_FALSE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_CONTROL)));
  EXPECT_FALSE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_A)));
}

TEST(VoiceHotkeyTest, ModifierOnlyMatchesItsSideOnly) {
  const Hotkey hotkey = Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT);
  EXPECT_TRUE(hotkey.IsHotkeyKey(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
                   ui::DomCode::CONTROL_RIGHT, ui::EF_CONTROL_DOWN)));
  EXPECT_FALSE(hotkey.IsHotkeyKey(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
                   ui::DomCode::CONTROL_LEFT, ui::EF_CONTROL_DOWN)));
  EXPECT_FALSE(
      hotkey.IsHotkeyKey(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C,
                                      ui::DomCode::US_C, ui::EF_CONTROL_DOWN)));
}

TEST(VoiceHotkeyTest, NonModifierSingleKeyMatchesItsKey) {
  const Hotkey hotkey = Hotkey::FromSingleKey(ui::DomCode::F13);
  EXPECT_TRUE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_F13, ui::DomCode::F13)));
  // Events without a physical key match on their key code.
  EXPECT_TRUE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_F13)));
  EXPECT_FALSE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_F14, ui::DomCode::F14)));
}

TEST(VoiceHotkeyTest, EmptyMatchesNothing) {
  EXPECT_FALSE(Hotkey().IsHotkeyKey(KeyPress(ui::VKEY_A, ui::DomCode::US_A)));
}

// A key without a US-layout key code, e.g. Fn, only matches by physical key,
// not every event whose key code is unknown.
TEST(VoiceHotkeyTest, SingleKeyWithoutKeyCodeMatchesOnlyItsKey) {
  const Hotkey hotkey = Hotkey::FromSingleKey(ui::DomCode::FN);
  EXPECT_TRUE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_UNKNOWN, ui::DomCode::FN)));
  EXPECT_FALSE(hotkey.IsHotkeyKey(KeyPress(ui::VKEY_UNKNOWN)));
}

}  // namespace
}  // namespace voice
