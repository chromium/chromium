// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/hotkeys/modifier_key_press_observer.h"

#include <memory>

#include "base/functional/bind.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/views/test/views_test_base.h"

namespace voice {
namespace {

class ModifierKeyPressObserverTest : public views::ViewsTestBase {
 public:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    // Unretained is safe: `this` owns `observer_`.
    observer_ = std::make_unique<ModifierKeyPressObserver>(
        Hotkey::FromSingleKey(ui::DomCode::CONTROL_RIGHT),
        base::BindRepeating(&ModifierKeyPressObserverTest::OnPressed,
                            base::Unretained(this)));
  }

  void TearDown() override {
    observer_.reset();
    views::ViewsTestBase::TearDown();
  }

 protected:
  void SendKeyEvent(ui::EventType type,
                    ui::KeyboardCode key_code,
                    ui::DomCode code,
                    int flags) {
    observer_->OnEvent(ui::KeyEvent(type, key_code, code, flags));
  }

  void PressRightCtrl(int flags = ui::EF_CONTROL_DOWN) {
    SendKeyEvent(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
                 ui::DomCode::CONTROL_RIGHT, flags);
  }

  void ReleaseRightCtrl() {
    SendKeyEvent(ui::EventType::kKeyReleased, ui::VKEY_CONTROL,
                 ui::DomCode::CONTROL_RIGHT, ui::EF_NONE);
  }

  void OnPressed() { ++pressed_count_; }

  std::unique_ptr<ModifierKeyPressObserver> observer_;
  int pressed_count_ = 0;
};

TEST_F(ModifierKeyPressObserverTest, PressRunsCallback) {
  PressRightCtrl();
  EXPECT_EQ(pressed_count_, 1);
}

TEST_F(ModifierKeyPressObserverTest, PressWithoutOwnFlagRunsCallback) {
  // Some platforms don't set the key's own flag on its press.
  PressRightCtrl(ui::EF_NONE);
  EXPECT_EQ(pressed_count_, 1);
}

TEST_F(ModifierKeyPressObserverTest, AutoRepeatsAreIgnored) {
  PressRightCtrl();
  PressRightCtrl(ui::EF_CONTROL_DOWN | ui::EF_IS_REPEAT);
  EXPECT_EQ(pressed_count_, 1);
}

// E.g. hold Right Ctrl, Alt+Tab to another app and release it there: the
// release is never seen, but the next press still runs the callback.
TEST_F(ModifierKeyPressObserverTest, PressAfterUnseenReleaseRunsCallback) {
  PressRightCtrl();
  PressRightCtrl();
  EXPECT_EQ(pressed_count_, 2);
}

TEST_F(ModifierKeyPressObserverTest, ReleaseDoesNotRunCallback) {
  ReleaseRightCtrl();
  EXPECT_EQ(pressed_count_, 0);
}

TEST_F(ModifierKeyPressObserverTest, OtherSideDoesNotRunCallback) {
  SendKeyEvent(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
               ui::DomCode::CONTROL_LEFT, ui::EF_CONTROL_DOWN);
  EXPECT_EQ(pressed_count_, 0);
}

TEST_F(ModifierKeyPressObserverTest, PressWithOtherModifierDoesNotRunCallback) {
  // E.g. Shift+Right Ctrl or AltGr+Right Ctrl is the start of a chord.
  PressRightCtrl(ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  PressRightCtrl(ui::EF_CONTROL_DOWN | ui::EF_ALTGR_DOWN);
  EXPECT_EQ(pressed_count_, 0);
}

TEST_F(ModifierKeyPressObserverTest, OtherKeysDoNotRunCallback) {
  SendKeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C, ui::DomCode::US_C,
               ui::EF_CONTROL_DOWN);
  EXPECT_EQ(pressed_count_, 0);
}

}  // namespace
}  // namespace voice
