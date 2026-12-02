// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/x11/x11_input_method_context.h"

#include <memory>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/fake_text_input_client.h"
#include "ui/base/ime/ime_key_event_dispatcher.h"
#include "ui/base/ime/linux/input_method_auralinux.h"
#include "ui/base/ime/linux/linux_input_method_context_factory.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace ui {

namespace {

class TestDelegate : public LinuxInputMethodContextDelegate {
 public:
  TestDelegate() = default;
  ~TestDelegate() override = default;

  // LinuxInputMethodContextDelegate:
  gfx::AcceleratedWidget GetClientWindowKey() const override {
    return gfx::kNullAcceleratedWidget;
  }
  void OnCommit(const std::u16string& text) override {
    commits.push_back(text);
  }
  void OnConfirmCompositionText(bool keep_selection) override {}
  void OnDeleteSurroundingText(size_t before, size_t after) override {}
  void OnPreeditChanged(const CompositionText& composition_text) override {
    preedit = composition_text.text;
  }
  void OnPreeditEnd() override {}
  void OnPreeditStart() override {}
  void OnSetPreeditRegion(const gfx::Range& range,
                          const std::vector<ImeTextSpan>& spans) override {}
  void OnSetVirtualKeyboardOccludedBounds(
      const gfx::Rect& screen_bounds) override {}
  void OnInsertImage(const GURL& src) override {}

  std::u16string preedit;
  std::vector<std::u16string> commits;
};

class TestImeKeyEventDispatcher : public ImeKeyEventDispatcher {
 public:
  EventDispatchDetails DispatchKeyEventPostIME(KeyEvent* key_event) override {
    dispatched_key_codes.push_back(key_event->key_code());
    return EventDispatchDetails();
  }

  std::vector<KeyboardCode> dispatched_key_codes;
};

KeyEvent CreateKeyPress(KeyboardCode key_code, DomCode code, DomKey key) {
  return KeyEvent(EventType::kKeyPressed, key_code, code, EF_NONE, key,
                  EventTimeForNow());
}

}  // namespace

TEST(X11InputMethodContextTest, ComposesDeadKey) {
  TestDelegate delegate;
  X11InputMethodContext context(&delegate);

  EXPECT_TRUE(context.DispatchKeyEvent(
      CreateKeyPress(VKEY_UNKNOWN, DomCode::NONE,
                     DomKey::DeadKeyFromCombiningCharacter(0x0301))));
  EXPECT_EQ(delegate.preedit, u"\u00B4");
  EXPECT_TRUE(delegate.commits.empty());

  EXPECT_TRUE(context.DispatchKeyEvent(
      CreateKeyPress(VKEY_A, DomCode::US_A, DomKey::FromCharacter('a'))));
  EXPECT_EQ(delegate.preedit, u"");
  EXPECT_EQ(delegate.commits, std::vector<std::u16string>{u"\u00E1"});

  // Keys outside a compose sequence are not consumed.
  EXPECT_FALSE(context.DispatchKeyEvent(
      CreateKeyPress(VKEY_B, DomCode::US_B, DomKey::FromCharacter('b'))));
}

TEST(X11InputMethodContextTest, InputMethodAuraLinuxComposesDeadKey) {
  base::AutoReset<LinuxInputMethodContextFactory> reset_test_factory(
      &GetInputMethodContextFactoryForTest(), LinuxInputMethodContextFactory());
  base::AutoReset<LinuxInputMethodContextFactory> reset_ozone_factory(
      &GetInputMethodContextFactoryForOzone(),
      base::BindRepeating([](LinuxInputMethodContextDelegate* delegate)
                              -> std::unique_ptr<LinuxInputMethodContext> {
        return std::make_unique<X11InputMethodContext>(delegate);
      }));

  TestImeKeyEventDispatcher dispatcher;
  InputMethodAuraLinux input_method(&dispatcher, gfx::kNullAcceleratedWidget);
  FakeTextInputClient client(&input_method, {.type = TEXT_INPUT_TYPE_TEXT});
  client.Focus();

  KeyEvent dead_acute =
      CreateKeyPress(VKEY_UNKNOWN, DomCode::NONE,
                     DomKey::DeadKeyFromCombiningCharacter(0x0301));
  input_method.DispatchKeyEvent(&dead_acute);
  EXPECT_TRUE(client.HasCompositionText());
  EXPECT_EQ(client.text(), u"\u00B4");
  EXPECT_EQ(client.composition_range(), gfx::Range(0, 1));

  KeyEvent key_a =
      CreateKeyPress(VKEY_A, DomCode::US_A, DomKey::FromCharacter('a'));
  input_method.DispatchKeyEvent(&key_a);
  EXPECT_FALSE(client.HasCompositionText());
  EXPECT_EQ(client.text(), u"\u00E1");

  KeyEvent key_b =
      CreateKeyPress(VKEY_B, DomCode::US_B, DomKey::FromCharacter('b'));
  input_method.DispatchKeyEvent(&key_b);
  EXPECT_FALSE(client.HasCompositionText());
  EXPECT_EQ(client.text(), u"\u00E1");
  EXPECT_EQ(
      dispatcher.dispatched_key_codes,
      (std::vector<KeyboardCode>{VKEY_PROCESSKEY, VKEY_PROCESSKEY, VKEY_B}));
}

}  // namespace ui
