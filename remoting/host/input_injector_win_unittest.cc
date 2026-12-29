// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_injector_win.h"

#include <windows.h>

#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "remoting/host/win/input_extra_info.h"
#include "remoting/proto/event.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/keycodes/dom/dom_code.h"

namespace remoting {

namespace {

using protocol::KeyEvent;

KeyEvent MakeKeyEvent(ui::DomCode dom_code,
                      bool pressed,
                      std::optional<bool> caps_lock_state = std::nullopt,
                      std::optional<bool> num_lock_state = std::nullopt) {
  KeyEvent event;
  event.set_usb_keycode(static_cast<uint32_t>(dom_code));
  event.set_pressed(pressed);
  if (caps_lock_state.has_value()) {
    event.set_caps_lock_state(*caps_lock_state);
  }
  if (num_lock_state.has_value()) {
    event.set_num_lock_state(*num_lock_state);
  }
  return event;
}

class InputInjectorWinTest : public testing::Test {
 protected:
  void SetUp() override {
    injector_ = std::make_unique<InputInjectorWin>(
        task_environment_.GetMainThreadTaskRunner(),
        task_environment_.GetMainThreadTaskRunner());
    injector_->SetSendInputCallbackForTesting(base::BindRepeating(
        &InputInjectorWinTest::FakeSendInput, base::Unretained(this)));
    injector_->SetGetKeyStateCallbackForTesting(base::BindRepeating(
        &InputInjectorWinTest::FakeGetKeyState, base::Unretained(this)));
  }

  void TearDown() override {
    injector_.reset();
    // Flush the StopTouchInjector task posted by Core::Stop().
    base::RunLoop run_loop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  UINT FakeSendInput(base::span<INPUT> inputs) {
    for (const INPUT& input : inputs) {
      sent_inputs_.push_back(input);
      if (input.type == INPUT_KEYBOARD &&
          (input.ki.dwFlags & KEYEVENTF_SCANCODE) == 0 &&
          (input.ki.dwFlags & KEYEVENTF_KEYUP) == 0) {
        if (input.ki.wVk == VK_NUMLOCK) {
          num_lock_state_ = !num_lock_state_;
        } else if (input.ki.wVk == VK_CAPITAL) {
          caps_lock_state_ = !caps_lock_state_;
        }
      }
    }
    return static_cast<UINT>(inputs.size());
  }

  SHORT FakeGetKeyState(int virtual_key) {
    if (virtual_key == VK_NUMLOCK) {
      return num_lock_state_ ? 1 : 0;
    }
    if (virtual_key == VK_CAPITAL) {
      return caps_lock_state_ ? 1 : 0;
    }
    return 0;
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<InputInjectorWin> injector_;
  std::vector<INPUT> sent_inputs_;
  bool num_lock_state_ = false;
  bool caps_lock_state_ = false;
};

TEST_F(InputInjectorWinTest, InjectKeyEventSendsScancode) {
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::US_A, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::US_A, false));

  ASSERT_EQ(sent_inputs_.size(), 2u);
  EXPECT_EQ(sent_inputs_[0].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x1E);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);

  EXPECT_EQ(sent_inputs_[1].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[1].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[1].ki.wScan, 0x1E);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[1].ki.dwExtraInfo, kCrdInputExtraInfo);
}

TEST_F(InputInjectorWinTest, InjectExtendedScancodeKeySetsExtendedFlag) {
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::ARROW_LEFT, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::ARROW_LEFT, false));

  ASSERT_EQ(sent_inputs_.size(), 2u);
  EXPECT_EQ(sent_inputs_[0].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x4B);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY));
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);

  EXPECT_EQ(sent_inputs_[1].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[1].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[1].ki.wScan, 0x4B);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY |
                               KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[1].ki.dwExtraInfo, kCrdInputExtraInfo);
}

TEST_F(InputInjectorWinTest, ExplicitCapsLockFlagIsRespected) {
  ASSERT_FALSE(caps_lock_state_);

  // Mismatched state emits VK_CAPITAL down + up before the key scancode.
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::US_A, true, true));
  EXPECT_TRUE(caps_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 3u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, VK_CAPITAL);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, 0u);
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);
  EXPECT_EQ(sent_inputs_[1].ki.wVk, VK_CAPITAL);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[1].ki.dwExtraInfo, kCrdInputExtraInfo);
  EXPECT_EQ(sent_inputs_[2].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[2].ki.wScan, 0x1E);
  EXPECT_EQ(sent_inputs_[2].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[2].ki.dwExtraInfo, kCrdInputExtraInfo);

  // Matching state emits only the key scancode (no lock toggle).
  sent_inputs_.clear();
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::US_A, true, true));
  EXPECT_TRUE(caps_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 1u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x1E);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);

  // Toggling back off emits VK_CAPITAL down + up before the key scancode.
  sent_inputs_.clear();
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::US_A, true, false));
  EXPECT_FALSE(caps_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 3u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, VK_CAPITAL);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, 0u);
  EXPECT_EQ(sent_inputs_[1].ki.wVk, VK_CAPITAL);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[2].ki.wScan, 0x1E);
  EXPECT_EQ(sent_inputs_[2].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
}

TEST_F(InputInjectorWinTest, ExplicitNumLockFlagIsRespected) {
  ASSERT_FALSE(num_lock_state_);

  // Mismatched state emits VK_NUMLOCK down + up before the key scancode.
  injector_->InjectKeyEvent(
      MakeKeyEvent(ui::DomCode::NUMPAD1, true, std::nullopt, true));
  EXPECT_TRUE(num_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 3u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, 0u);
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);
  EXPECT_EQ(sent_inputs_[1].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[1].ki.dwExtraInfo, kCrdInputExtraInfo);
  EXPECT_EQ(sent_inputs_[2].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[2].ki.wScan, 0x4F);
  EXPECT_EQ(sent_inputs_[2].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[2].ki.dwExtraInfo, kCrdInputExtraInfo);

  // Matching state emits only the key scancode (no lock toggle).
  sent_inputs_.clear();
  injector_->InjectKeyEvent(
      MakeKeyEvent(ui::DomCode::NUMPAD1, true, std::nullopt, true));
  EXPECT_TRUE(num_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 1u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x4F);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[0].ki.dwExtraInfo, kCrdInputExtraInfo);

  // Toggling back off emits VK_NUMLOCK down + up before the key scancode.
  sent_inputs_.clear();
  injector_->InjectKeyEvent(
      MakeKeyEvent(ui::DomCode::NUMPAD1, true, std::nullopt, false));
  EXPECT_FALSE(num_lock_state_);
  ASSERT_EQ(sent_inputs_.size(), 3u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, 0u);
  EXPECT_EQ(sent_inputs_[1].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_KEYUP));
  EXPECT_EQ(sent_inputs_[2].ki.wScan, 0x4F);
  EXPECT_EQ(sent_inputs_[2].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
}

TEST_F(InputInjectorWinTest, MissingNumLockFlagLeavesNumLockUnchanged) {
  ASSERT_FALSE(num_lock_state_);

  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, false));
  EXPECT_FALSE(num_lock_state_);
  EXPECT_EQ(sent_inputs_.size(), 2u);

  sent_inputs_.clear();
  num_lock_state_ = true;
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, false));
  EXPECT_TRUE(num_lock_state_);
  EXPECT_EQ(sent_inputs_.size(), 2u);
}

TEST_F(InputInjectorWinTest, NumLockKeypressTogglesNumLockWithoutFlag) {
  ASSERT_FALSE(num_lock_state_);

  // Key event omitting num_lock_state leaves NumLock unchanged (off).
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, false));
  EXPECT_FALSE(num_lock_state_);

  sent_inputs_.clear();

  // Injecting NumLock down/up without num_lock_state toggles NumLock on via
  // VK_NUMLOCK (not KEYEVENTF_SCANCODE).
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUM_LOCK, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUM_LOCK, false));
  EXPECT_TRUE(num_lock_state_);

  ASSERT_EQ(sent_inputs_.size(), 2u);
  EXPECT_EQ(sent_inputs_[0].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[0].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x45);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_EXTENDEDKEY));

  EXPECT_EQ(sent_inputs_[1].type, static_cast<DWORD>(INPUT_KEYBOARD));
  EXPECT_EQ(sent_inputs_[1].ki.wVk, VK_NUMLOCK);
  EXPECT_EQ(sent_inputs_[1].ki.wScan, 0x45);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP));

  // Subsequent key events omitting num_lock_state see NumLock on.
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUMPAD1, false));
  EXPECT_TRUE(num_lock_state_);

  // Injecting NumLock again toggles NumLock back off.
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUM_LOCK, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::NUM_LOCK, false));
  EXPECT_FALSE(num_lock_state_);
}

TEST_F(InputInjectorWinTest,
       CapsLockKeypressWithExplicitFlagDoesNotDoubleToggle) {
  ASSERT_FALSE(caps_lock_state_);

  // Clients that send caps_lock_state may set it on the CapsLock keydown event
  // itself. IsLockKey must recognize DomCode::CAPS_LOCK so SetLockStates is
  // skipped and only the scancode press/release is injected.
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::CAPS_LOCK, true, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::CAPS_LOCK, false, true));

  ASSERT_EQ(sent_inputs_.size(), 2u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x3A);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[1].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[1].ki.wScan, 0x3A);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP));
}

TEST_F(InputInjectorWinTest,
       NumLockKeypressWithExplicitFlagDoesNotDoubleToggle) {
  ASSERT_FALSE(num_lock_state_);

  // Clients that send num_lock_state may set it on the NumLock keydown event
  // itself. IsLockKey must recognize DomCode::NUM_LOCK so SetLockStates is
  // skipped and the keydown only toggles NumLock once.
  injector_->InjectKeyEvent(
      MakeKeyEvent(ui::DomCode::NUM_LOCK, true, std::nullopt, true));
  injector_->InjectKeyEvent(
      MakeKeyEvent(ui::DomCode::NUM_LOCK, false, std::nullopt, true));
  EXPECT_TRUE(num_lock_state_);
  EXPECT_EQ(sent_inputs_.size(), 2u);
}

TEST_F(InputInjectorWinTest, PauseKeyIsNotTreatedAsNumLock) {
  ASSERT_FALSE(num_lock_state_);

  // Pause shares scan code 0x45 (without 0xE0 prefix) with NumLock. Verify it
  // stays on the KEYEVENTF_SCANCODE path rather than taking the VK_NUMLOCK
  // virtual-key path.
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::PAUSE, true));
  injector_->InjectKeyEvent(MakeKeyEvent(ui::DomCode::PAUSE, false));
  EXPECT_FALSE(num_lock_state_);

  ASSERT_EQ(sent_inputs_.size(), 2u);
  EXPECT_EQ(sent_inputs_[0].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[0].ki.wScan, 0x45);
  EXPECT_EQ(sent_inputs_[0].ki.dwFlags, static_cast<DWORD>(KEYEVENTF_SCANCODE));
  EXPECT_EQ(sent_inputs_[1].ki.wVk, 0);
  EXPECT_EQ(sent_inputs_[1].ki.wScan, 0x45);
  EXPECT_EQ(sent_inputs_[1].ki.dwFlags,
            static_cast<DWORD>(KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP));
}

}  // namespace

}  // namespace remoting
