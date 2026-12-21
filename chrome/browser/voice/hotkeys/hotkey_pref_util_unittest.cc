// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/hotkey_pref_util.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/voice/features.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace voice {
namespace {

TEST(HotkeyPrefUtilTest, EmptyPrefIsEmpty) {
  EXPECT_TRUE(ParseAcceleratorHotkey("").IsEmpty());
}

TEST(HotkeyPrefUtilTest, UnparsablePrefIsEmpty) {
  EXPECT_TRUE(ParseAcceleratorHotkey("NotAShortcut").IsEmpty());
}

TEST(HotkeyPrefUtilTest, ModifierlessPrefIsEmpty) {
  EXPECT_TRUE(ParseAcceleratorHotkey("D").IsEmpty());
}

TEST(HotkeyPrefUtilTest, ValidPrefIsParsed) {
  const ui::Accelerator accelerator(ui::VKEY_D,
                                    ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  EXPECT_EQ(
      ParseAcceleratorHotkey(ui::Command::AcceleratorToString(accelerator)),
      accelerator);
}

class ParseHotkeyTest : public testing::Test {
 protected:
  base::test::ScopedFeatureList feature_list_{kVoiceSingleKeyHotkeys};
};

TEST_F(ParseHotkeyTest, EmptyAndInvalidPrefsAreEmpty) {
  EXPECT_TRUE(ParseHotkey("").IsEmpty());
  EXPECT_TRUE(ParseHotkey("NotAShortcut").IsEmpty());
  EXPECT_TRUE(ParseHotkey("D").IsEmpty());
}

TEST_F(ParseHotkeyTest, ChordIsParsed) {
  const ui::Accelerator accelerator(ui::VKEY_D,
                                    ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  EXPECT_EQ(ParseHotkey(ui::Command::AcceleratorToString(accelerator)),
            Hotkey::FromAccelerator(accelerator));
}

TEST_F(ParseHotkeyTest, AllowedSingleKeysAreParsed) {
  EXPECT_EQ(ParseHotkey("ControlRight"),
            Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT));
  EXPECT_EQ(ParseHotkey("ControlLeft"),
            Hotkey::FromSingleKey(ui::DomCode::CONTROL_LEFT));
  EXPECT_EQ(ParseHotkey("F13"), Hotkey::FromSingleKey(ui::DomCode::F13));
  EXPECT_EQ(ParseHotkey("F24"), Hotkey::FromSingleKey(ui::DomCode::F24));
}

TEST_F(ParseHotkeyTest, DisallowedSingleKeysAreEmpty) {
  for (const char* pref_value :
       {"KeyD", "Space", "Enter", "Escape", "Tab", "CapsLock", "ShiftLeft",
        "ShiftRight", "ArrowUp"}) {
    EXPECT_TRUE(ParseHotkey(pref_value).IsEmpty()) << pref_value;
  }
}

TEST(HotkeyPrefUtilTest, SingleKeysAreEmptyWhenFeatureIsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kVoiceSingleKeyHotkeys);
  EXPECT_TRUE(ParseHotkey("ControlRight").IsEmpty());
  EXPECT_TRUE(ParseHotkey("F13").IsEmpty());
  // Chords still work.
  EXPECT_FALSE(ParseHotkey("Ctrl+Shift+D").IsEmpty());
}

TEST_F(ParseHotkeyTest, PrefStringRoundTrips) {
  for (const Hotkey& hotkey :
       {Hotkey::FromAccelerator(ui::Accelerator(
            ui::VKEY_D, ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN)),
        Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT),
        Hotkey::FromSingleKey(ui::DomCode::F13)}) {
    EXPECT_EQ(ParseHotkey(HotkeyToPrefString(hotkey)), hotkey);
  }
  EXPECT_EQ(HotkeyToPrefString(Hotkey()), "");
  EXPECT_EQ(
      HotkeyToPrefString(Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT)),
      "ControlRight");
}

TEST(IsAllowedSingleKeyTest, CtrlAndHighFunctionKeysAreAllowed) {
  EXPECT_TRUE(IsAllowedSingleKey(ui::DomCode::CONTROL_LEFT));
  EXPECT_TRUE(IsAllowedSingleKey(ui::DomCode::CONTROL_RIGHT));
  EXPECT_TRUE(IsAllowedSingleKey(ui::DomCode::F13));
  EXPECT_TRUE(IsAllowedSingleKey(ui::DomCode::F24));
}

TEST(IsAllowedSingleKeyTest, TypingKeysAreNotAllowed) {
  for (ui::DomCode code :
       {ui::DomCode::US_A, ui::DomCode::SPACE, ui::DomCode::ENTER,
        ui::DomCode::ESCAPE, ui::DomCode::TAB, ui::DomCode::CAPS_LOCK,
        ui::DomCode::SHIFT_LEFT, ui::DomCode::SHIFT_RIGHT}) {
    EXPECT_FALSE(IsAllowedSingleKey(code));
  }
}

TEST(IsAllowedSingleKeyTest, PlatformSpecificKeys) {
  // Command and Option on Mac. Elsewhere, the Windows key is reserved by the
  // OS, Alt focuses the menu bar, and AltGr types characters.
  constexpr bool kExpected = BUILDFLAG(IS_MAC);
  EXPECT_EQ(kExpected, IsAllowedSingleKey(ui::DomCode::META_LEFT));
  EXPECT_EQ(kExpected, IsAllowedSingleKey(ui::DomCode::META_RIGHT));
  EXPECT_EQ(kExpected, IsAllowedSingleKey(ui::DomCode::ALT_LEFT));
  EXPECT_EQ(kExpected, IsAllowedSingleKey(ui::DomCode::ALT_RIGHT));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
TEST(IsAllowedSingleKeyTest, FunctionKeysChromeUsesAreNotAllowed) {
  // Reload and fullscreen.
  EXPECT_FALSE(IsAllowedSingleKey(ui::DomCode::F5));
  EXPECT_FALSE(IsAllowedSingleKey(ui::DomCode::F11));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

}  // namespace
}  // namespace voice
