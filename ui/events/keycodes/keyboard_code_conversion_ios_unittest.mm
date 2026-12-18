// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ui/events/keycodes/keyboard_code_conversion_ios.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"

@interface FakeKeyForTest : NSObject
@property(nonatomic, copy) NSString* characters;
@property(nonatomic) UIKeyboardHIDUsage keyCode;
@end

@implementation FakeKeyForTest
@end

#if BUILDFLAG(IS_IOS_TVOS)
@interface FakeUIPressForTest : NSObject
@property(nonatomic, strong) FakeKeyForTest* key;
@end

@implementation FakeUIPressForTest
@end
#else
@interface FakeBEKeyEntryForTest : NSObject
@property(nonatomic, strong) FakeKeyForTest* key;
@end

@implementation FakeBEKeyEntryForTest
@end
#endif  // BUILDFLAG(IS_IOS_TVOS)

namespace ui {

namespace {

using KeyboardCodeConversionIOSTest = PlatformTest;

TEST_F(KeyboardCodeConversionIOSTest, UnknownKeyCodeMapsToDomKeyNone) {
#if BUILDFLAG(IS_IOS_TVOS)
  EXPECT_EQ(DomKey::NONE, DomKeyFromKeyboardCode(nil, VKEY_UNKNOWN));
  EXPECT_EQ(DomCode::NONE, DomCodeFromUIPress(nil, VKEY_UNKNOWN));
#else
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(nil));
  EXPECT_EQ(DomCode::NONE, DomCodeFromBEKeyEntry(nil));
#endif
}

TEST_F(KeyboardCodeConversionIOSTest, KeyboardCodeFromUIKeyCode) {
  // Letters (including F=0x09 and J=0x0D, whose raw HID usages collide with
  // VKEY_TAB and VKEY_RETURN).
  EXPECT_EQ(VKEY_A, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardA));
  EXPECT_EQ(VKEY_F, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardF));
  EXPECT_EQ(VKEY_J, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardJ));
  EXPECT_EQ(VKEY_Z, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardZ));

  // Digits.
  EXPECT_EQ(VKEY_0, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboard0));
  EXPECT_EQ(VKEY_9, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboard9));

  // Navigation, editing, and Enter/Return keys.
  EXPECT_EQ(VKEY_RETURN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardReturnOrEnter));
  EXPECT_EQ(VKEY_RETURN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardReturn));
  EXPECT_EQ(VKEY_ESCAPE,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardEscape));
  EXPECT_EQ(VKEY_BACK, KeyboardCodeFromUIKeyCode(
                           UIKeyboardHIDUsageKeyboardDeleteOrBackspace));
  EXPECT_EQ(VKEY_DELETE,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardDeleteForward));
  EXPECT_EQ(VKEY_TAB, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardTab));
  EXPECT_EQ(VKEY_INSERT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardInsert));
  EXPECT_EQ(VKEY_HOME,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardHome));
  EXPECT_EQ(VKEY_END, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardEnd));
  EXPECT_EQ(VKEY_PRIOR,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardPageUp));
  EXPECT_EQ(VKEY_NEXT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardPageDown));
  EXPECT_EQ(VKEY_LEFT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardLeftArrow));
  EXPECT_EQ(VKEY_RIGHT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardRightArrow));
  EXPECT_EQ(VKEY_UP,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardUpArrow));
  EXPECT_EQ(VKEY_DOWN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardDownArrow));

  // Function keys.
  EXPECT_EQ(VKEY_F1, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardF1));
  EXPECT_EQ(VKEY_F12, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardF12));
  EXPECT_EQ(VKEY_F13, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardF13));
  EXPECT_EQ(VKEY_F24, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardF24));

  // Modifiers.
  EXPECT_EQ(VKEY_LCONTROL,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardLeftControl));
  EXPECT_EQ(VKEY_RCONTROL,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardRightControl));
  EXPECT_EQ(VKEY_LSHIFT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardLeftShift));
  EXPECT_EQ(VKEY_RSHIFT,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardRightShift));
  EXPECT_EQ(VKEY_LMENU,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardLeftAlt));
  EXPECT_EQ(VKEY_RMENU,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardRightAlt));
  EXPECT_EQ(VKEY_LWIN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardLeftGUI));
  EXPECT_EQ(VKEY_RWIN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardRightGUI));
  EXPECT_EQ(VKEY_CAPITAL,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardCapsLock));

  // Punctuation and ISO NonUSPound (merged into Backslash in W3C UI Events).
  EXPECT_EQ(VKEY_OEM_MINUS,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardHyphen));
  EXPECT_EQ(VKEY_OEM_5,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardNonUSPound));

  // Keypad and lock keys.
  EXPECT_EQ(VKEY_NUMPAD1, KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeypad1));
  EXPECT_EQ(VKEY_RETURN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeypadEnter));
  EXPECT_EQ(VKEY_NUMLOCK,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeypadNumLock));
  EXPECT_EQ(VKEY_SCROLL,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardScrollLock));

  // USB error usages (0x01-0x03), zero, and out-of-range usages.
  EXPECT_EQ(VKEY_UNKNOWN,
            KeyboardCodeFromUIKeyCode(static_cast<UIKeyboardHIDUsage>(0)));
  EXPECT_EQ(VKEY_UNKNOWN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardErrorRollOver));
  EXPECT_EQ(VKEY_UNKNOWN,
            KeyboardCodeFromUIKeyCode(UIKeyboardHIDUsageKeyboardPOSTFail));
  EXPECT_EQ(VKEY_UNKNOWN, KeyboardCodeFromUIKeyCode(
                              UIKeyboardHIDUsageKeyboardErrorUndefined));
  EXPECT_EQ(VKEY_UNKNOWN,
            KeyboardCodeFromUIKeyCode(static_cast<UIKeyboardHIDUsage>(-1)));
  EXPECT_EQ(VKEY_UNKNOWN, KeyboardCodeFromUIKeyCode(
                              static_cast<UIKeyboardHIDUsage>(0x10000)));
}

#if BUILDFLAG(IS_IOS_TVOS)
TEST_F(KeyboardCodeConversionIOSTest, DomKeyFromKeyboardCodeNilKey) {
  id press = [[FakeUIPressForTest alloc] init];
  EXPECT_EQ(DomKey::NONE, DomKeyFromKeyboardCode(press, VKEY_UNKNOWN));
  EXPECT_EQ(DomCode::NONE, DomCodeFromUIPress(press, VKEY_UNKNOWN));
  EXPECT_EQ(DomKey::ENTER, DomKeyFromKeyboardCode(press, VKEY_RETURN));
  EXPECT_EQ(DomCode::ENTER, DomCodeFromUIPress(press, VKEY_RETURN));
  EXPECT_EQ(DomKey::ENTER, DomKeyFromKeyboardCode(nil, VKEY_RETURN));
}
#else
TEST_F(KeyboardCodeConversionIOSTest, DomKeyFromBEKeyEntry) {
  auto make_entry = [](UIKeyboardHIDUsage key_code,
                       NSString* characters) -> id {
    FakeKeyForTest* key = [[FakeKeyForTest alloc] init];
    key.keyCode = key_code;
    key.characters = characters;
    FakeBEKeyEntryForTest* entry = [[FakeBEKeyEntryForTest alloc] init];
    entry.key = key;
    return entry;
  };

  // Printable character takes precedence over raw HID usage (J=0x0D collides
  // with VKEY_RETURN).
  EXPECT_EQ(
      DomKey::FromCharacter('j'),
      DomKeyFromBEKeyEntry(make_entry(UIKeyboardHIDUsageKeyboardJ, @"j")));

  // Empty, nil, or control characters hit the HID-usage fallback path, where
  // J (0x0D) and F (0x09) must not collide with VKEY_RETURN and VKEY_TAB.
  EXPECT_EQ(DomKey::NONE,
            DomKeyFromBEKeyEntry(make_entry(UIKeyboardHIDUsageKeyboardJ, @"")));
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(
                              make_entry(UIKeyboardHIDUsageKeyboardJ, @"\n")));
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(
                              make_entry(UIKeyboardHIDUsageKeyboardJ, @"\r")));
  EXPECT_EQ(DomKey::NONE,
            DomKeyFromBEKeyEntry(make_entry(UIKeyboardHIDUsageKeyboardJ, nil)));
  EXPECT_EQ(DomKey::NONE,
            DomKeyFromBEKeyEntry(make_entry(UIKeyboardHIDUsageKeyboardF, @"")));
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(make_entry(
                              UIKeyboardHIDUsageKeyboardF, @"\x06")));
  EXPECT_EQ(DomKey::NONE, DomKeyFromBEKeyEntry(
                              make_entry(UIKeyboardHIDUsageKeyboardF, @"\t")));

  // Non-character keys resolve via DomCodeToNonPrintableDomKey(), including
  // keys omitted from the previous VKEY-keyed table.
  EXPECT_EQ(DomKey::ENTER, DomKeyFromBEKeyEntry(make_entry(
                               UIKeyboardHIDUsageKeyboardReturnOrEnter, @"")));
  EXPECT_EQ(DomKey::INSERT, DomKeyFromBEKeyEntry(make_entry(
                                UIKeyboardHIDUsageKeyboardInsert, @"")));
  EXPECT_EQ(DomKey::F24, DomKeyFromBEKeyEntry(
                             make_entry(UIKeyboardHIDUsageKeyboardF24, @"")));
  EXPECT_EQ(DomKey::NUM_LOCK, DomKeyFromBEKeyEntry(make_entry(
                                  UIKeyboardHIDUsageKeypadNumLock, @"")));
}
#endif  // BUILDFLAG(IS_IOS_TVOS)

}  // namespace

}  // namespace ui
