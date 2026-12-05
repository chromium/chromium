// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/local_hotkey_input_monitor_mac.h"

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>
#include <unistd.h>

#include <cstdint>

#include "base/apple/scoped_cftyperef.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

constexpr CGEventFlags kControlOption =
    kCGEventFlagMaskControl | kCGEventFlagMaskAlternate;

base::apple::ScopedCFTypeRef<CGEventRef> CreateKeyEvent(
    CGEventType type,
    CGKeyCode keycode,
    CGEventFlags flags,
    int64_t source_pid = 0) {
  base::apple::ScopedCFTypeRef<CGEventRef> event(CGEventCreateKeyboardEvent(
      nullptr, keycode, /*keyDown=*/type == kCGEventKeyDown));
  EXPECT_TRUE(event);
  CGEventSetType(event.get(), type);
  CGEventSetFlags(event.get(), flags);
  CGEventSetIntegerValueField(event.get(), kCGEventSourceUnixProcessID,
                              source_pid);
  EXPECT_EQ(
      CGEventGetIntegerValueField(event.get(), kCGEventSourceUnixProcessID),
      source_pid);
  return event;
}

TEST(LocalHotkeyInputMonitorMacTest, ControlOptionEscapeIsDetected) {
  auto event = CreateKeyEvent(kCGEventKeyDown, kVK_Escape, kControlOption);
  EXPECT_TRUE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, event.get()));
}

TEST(LocalHotkeyInputMonitorMacTest, IgnoredModifierBitsAreAllowed) {
  // Caps Lock, Fn and the non-coalesced bit do not affect the shortcut.
  auto event = CreateKeyEvent(kCGEventKeyDown, kVK_Escape,
                              kControlOption | kCGEventFlagMaskAlphaShift |
                                  kCGEventFlagMaskSecondaryFn |
                                  kCGEventFlagMaskNonCoalesced);
  EXPECT_TRUE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, event.get()));
}

TEST(LocalHotkeyInputMonitorMacTest, SingleModifierIsRejected) {
  auto control_only =
      CreateKeyEvent(kCGEventKeyDown, kVK_Escape, kCGEventFlagMaskControl);
  EXPECT_FALSE(
      IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, control_only.get()));

  auto option_only =
      CreateKeyEvent(kCGEventKeyDown, kVK_Escape, kCGEventFlagMaskAlternate);
  EXPECT_FALSE(
      IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, option_only.get()));

  auto no_modifiers = CreateKeyEvent(kCGEventKeyDown, kVK_Escape, 0);
  EXPECT_FALSE(
      IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, no_modifiers.get()));
}

TEST(LocalHotkeyInputMonitorMacTest, ExtraModifiersAreRejected) {
  // Command+Option+Escape (Force Quit) must not disconnect the session.
  auto force_quit =
      CreateKeyEvent(kCGEventKeyDown, kVK_Escape,
                     kCGEventFlagMaskCommand | kCGEventFlagMaskAlternate);
  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, force_quit.get()));

  auto with_command = CreateKeyEvent(kCGEventKeyDown, kVK_Escape,
                                     kControlOption | kCGEventFlagMaskCommand);
  EXPECT_FALSE(
      IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, with_command.get()));

  auto with_shift = CreateKeyEvent(kCGEventKeyDown, kVK_Escape,
                                   kControlOption | kCGEventFlagMaskShift);
  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, with_shift.get()));
}

TEST(LocalHotkeyInputMonitorMacTest, OtherKeysAndEventTypesAreRejected) {
  auto other_key = CreateKeyEvent(kCGEventKeyDown, kVK_ANSI_A, kControlOption);
  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, other_key.get()));

  auto key_up = CreateKeyEvent(kCGEventKeyUp, kVK_Escape, kControlOption);
  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyUp, key_up.get()));

  auto flags_changed =
      CreateKeyEvent(kCGEventFlagsChanged, kVK_Escape, kControlOption);
  EXPECT_FALSE(
      IsLocalDisconnectHotkeyEvent(kCGEventFlagsChanged, flags_changed.get()));

  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, nullptr));
}

TEST(LocalHotkeyInputMonitorMacTest, EventsInjectedByThisProcessAreRejected) {
  auto event =
      CreateKeyEvent(kCGEventKeyDown, kVK_Escape, kControlOption, getpid());
  EXPECT_FALSE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, event.get()));
}

TEST(LocalHotkeyInputMonitorMacTest, EventsFromOtherLocalSoftwareAreDetected) {
  // Assistive tools post keyboard events from their own process.
  auto event =
      CreateKeyEvent(kCGEventKeyDown, kVK_Escape, kControlOption, getpid() + 1);
  EXPECT_TRUE(IsLocalDisconnectHotkeyEvent(kCGEventKeyDown, event.get()));
}

}  // namespace
}  // namespace remoting
