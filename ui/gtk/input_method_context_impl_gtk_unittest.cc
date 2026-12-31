// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/input_method_context_impl_gtk.h"

#include <dlfcn.h>
#include <glib-object.h>
#include <glib.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_environment_variable_override.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/ime_text_span.h"
#include "ui/base/ime/linux/linux_input_method_context.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes_posix.h"
#include "ui/events/ozone/events_ozone.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/xproto.h"
#include "ui/gtk/gtk_ui_platform_stub.h"
#include "url/gurl.h"

namespace gtk {

namespace {

constexpr uint8_t kUnusedKeyCode = 248;
constexpr uint8_t kKeyACode = 38;
constexpr uint8_t kMinusKeyCode = 20;
constexpr uint8_t kShiftLeftKeyCode = 50;
constexpr uint32_t kDeadAcuteKeySym = 0xfe51;  // XK_dead_acute
constexpr uint32_t kMultiKeySym = 0xff20;      // XK_Multi_key
constexpr uint32_t kShiftMask = 1;
constexpr int32_t kCombiningAcute = 0x0301;

class TestInputMethodContextDelegate
    : public ui::LinuxInputMethodContextDelegate {
 public:
  gfx::AcceleratedWidget GetClientWindowKey() const override {
    return gfx::kNullAcceleratedWidget;
  }
  void OnCommit(const std::u16string& text) override {
    committed_text_ += text;
  }
  void OnConfirmCompositionText(bool keep_selection) override {}
  void OnDeleteSurroundingText(size_t before, size_t after) override {
    deleted_before_ = before;
    deleted_after_ = after;
  }
  void OnPreeditChanged(const ui::CompositionText& composition_text) override {}
  void OnPreeditEnd() override {}
  void OnPreeditStart() override {}
  void OnSetPreeditRegion(const gfx::Range& range,
                          const std::vector<ui::ImeTextSpan>& spans) override {}
  void OnSetVirtualKeyboardOccludedBounds(
      const gfx::Rect& screen_bounds) override {}
  void OnInsertImage(const GURL& src) override {}

  const std::u16string& committed_text() const { return committed_text_; }
  void ClearCommittedText() { committed_text_.clear(); }
  size_t deleted_before() const { return deleted_before_; }
  size_t deleted_after() const { return deleted_after_; }

 private:
  std::u16string committed_text_;
  size_t deleted_before_ = 0;
  size_t deleted_after_ = 0;
};

ui::KeyEvent MakeX11KeyEvent(ui::EventType type,
                             ui::KeyboardCode key_code,
                             ui::DomCode dom_code,
                             ui::DomKey dom_key,
                             uint8_t hw_keycode,
                             uint32_t state = 0) {
  ui::KeyEvent event(type, key_code, dom_code, ui::EF_NONE, dom_key,
                     base::TimeTicks());
  ui::Event::Properties properties;
  properties.emplace(ui::kPropertyKeyboardHwKeyCode,
                     std::vector<uint8_t>{hw_keycode});
  properties.emplace(ui::kPropertyKeyboardGroup, std::vector<uint8_t>{0});
  properties.emplace(ui::kPropertyKeyboardState,
                     std::vector<uint8_t>{
                         static_cast<uint8_t>(state),
                         static_cast<uint8_t>(state >> 8),
                         static_cast<uint8_t>(state >> 16),
                         static_cast<uint8_t>(state >> 24),
                     });
  event.SetProperties(properties);
  return event;
}

void FlushGlibEvents() {
  while (g_main_context_iteration(nullptr, FALSE)) {
  }
}

// Maps `kUnusedKeyCode` to `keysym` until the returned runner is destroyed.
base::ScopedClosureRunner MapUnusedKeyCode(uint32_t keysym) {
  auto* connection = x11::Connection::Get();
  auto orig_reply =
      connection
          ->GetKeyboardMapping({static_cast<x11::KeyCode>(kUnusedKeyCode), 1})
          .Sync();
  CHECK(orig_reply);

  connection
      ->ChangeKeyboardMapping(1, static_cast<x11::KeyCode>(kUnusedKeyCode), 1,
                              {static_cast<x11::KeySym>(keysym)})
      .Sync();
  FlushGlibEvents();

  uint8_t orig_per_keycode = orig_reply->keysyms_per_keycode;
  std::vector<x11::KeySym> orig_syms = std::move(orig_reply->keysyms);
  return base::ScopedClosureRunner(base::BindOnce(
      [](uint8_t per_keycode, std::vector<x11::KeySym> syms) {
        if (per_keycode > 0) {
          x11::Connection::Get()
              ->ChangeKeyboardMapping(1,
                                      static_cast<x11::KeyCode>(kUnusedKeyCode),
                                      per_keycode, syms)
              .Sync();
          FlushGlibEvents();
        }
      },
      orig_per_keycode, std::move(orig_syms)));
}

// Returns the GTK function `name`. GTK is loaded with dlopen(RTLD_GLOBAL) and
// is not linked into this test.
template <typename Fn>
Fn GetGtkFunction(const char* name) {
  auto fn = reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, name));
  CHECK(fn) << name;
  return fn;
}

// Returns the surrounding text and cursor byte index that `context` gives to
// input methods, or an empty string and -1 if it gives none.
std::pair<std::string, int> GetSurrounding(GtkIMContext* context) {
  auto get_surrounding =
      GetGtkFunction<gboolean (*)(GtkIMContext*, gchar**, gint*)>(
          "gtk_im_context_get_surrounding");
  gchar* text = nullptr;
  gint cursor_index = -1;
  if (!get_surrounding(context, &text, &cursor_index)) {
    return {std::string(), -1};
  }
  std::string result(text);
  g_free(text);
  return {result, cursor_index};
}

}  // namespace

// Regression test for crbug.com/357905826: GtkIMContextSimple (both directly
// and as the fallback slave of GtkIMMulticontext / IBus-GTK) filters every
// KeyRelease while a dead-key compose sequence is active, which previously
// caused InputMethodContextImplGtk::DispatchKeyEvent() to report KeyRelease
// events as handled and drop DOM keyup events.
TEST(InputMethodContextImplGtkTest,
     DeadKeyDoesNotFilterKeyReleaseAndStillComposes) {
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner restore_keymap = MapUnusedKeyCode(kDeadAcuteKeySym);

  for (const char* im_module : {"", "gtk-im-context-simple"}) {
    SCOPED_TRACE(im_module);
    std::unique_ptr<base::ScopedEnvironmentVariableOverride> im_override;
    if (*im_module) {
      im_override = std::make_unique<base::ScopedEnvironmentVariableOverride>(
          "GTK_IM_MODULE", im_module);
    }

    GtkUiPlatformStub platform;
    TestInputMethodContextDelegate delegate;
    InputMethodContextImplGtk context(&delegate, &platform);

    for (ui::TextInputType input_type :
         {ui::TEXT_INPUT_TYPE_NONE, ui::TEXT_INPUT_TYPE_TEXT}) {
      SCOPED_TRACE(input_type);
      delegate.ClearCommittedText();

      ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
      attrs.input_type = input_type;
      context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                          ui::TextInputClient::FOCUS_REASON_OTHER);

      ui::KeyEvent dead_press = MakeX11KeyEvent(
          ui::EventType::kKeyPressed, ui::VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
          ui::DomKey::DeadKeyFromCombiningCharacter(kCombiningAcute),
          kUnusedKeyCode);
      EXPECT_TRUE(context.DispatchKeyEvent(dead_press));
      EXPECT_TRUE(delegate.committed_text().empty());

      // Neither the dead key release nor a modifier key release while the dead
      // key compose sequence is pending should be reported as consumed.
      ui::KeyEvent dead_release = MakeX11KeyEvent(
          ui::EventType::kKeyReleased, ui::VKEY_OEM_4,
          ui::DomCode::BRACKET_LEFT,
          ui::DomKey::DeadKeyFromCombiningCharacter(kCombiningAcute),
          kUnusedKeyCode);
      EXPECT_FALSE(context.DispatchKeyEvent(dead_release));

      ui::KeyEvent shift_release = MakeX11KeyEvent(
          ui::EventType::kKeyReleased, ui::VKEY_SHIFT, ui::DomCode::SHIFT_LEFT,
          ui::DomKey::SHIFT, kShiftLeftKeyCode);
      EXPECT_FALSE(context.DispatchKeyEvent(shift_release));

      // Subsequent base character still completes the dead-key composition (á).
      ui::KeyEvent a_press = MakeX11KeyEvent(
          ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
          ui::DomKey::FromCharacter('a'), kKeyACode);
      EXPECT_TRUE(context.DispatchKeyEvent(a_press));
      EXPECT_EQ(delegate.committed_text(), u"\u00e1");

      ui::KeyEvent a_release = MakeX11KeyEvent(
          ui::EventType::kKeyReleased, ui::VKEY_A, ui::DomCode::US_A,
          ui::DomKey::FromCharacter('a'), kKeyACode);
      EXPECT_FALSE(context.DispatchKeyEvent(a_release));
    }
  }
}

TEST(InputMethodContextImplGtkTest,
     KeyReleaseRespectsAsyncImeHandledStateFlag) {
  base::ScopedEnvironmentVariableOverride im_override("GTK_IM_MODULE",
                                                      "gtk-im-context-simple");
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner restore_keymap = MapUnusedKeyCode(kDeadAcuteKeySym);

  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_TEXT;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);

  ui::KeyEvent dead_press = MakeX11KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
      ui::DomKey::DeadKeyFromCombiningCharacter(kCombiningAcute),
      kUnusedKeyCode);
  EXPECT_TRUE(context.DispatchKeyEvent(dead_press));

  // Fallback release events re-injected with kPropertyKeyboardImeIgnoredFlag
  // must not be swallowed by GtkIMContextSimple.
  constexpr uint32_t kIgnoredState = ui::kPropertyKeyboardImeIgnoredFlag
                                     << ui::kPropertyKeyboardImeFlagOffset;
  ui::KeyEvent ignored_release = MakeX11KeyEvent(
      ui::EventType::kKeyReleased, ui::VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
      ui::DomKey::DeadKeyFromCombiningCharacter(kCombiningAcute),
      kUnusedKeyCode, kIgnoredState);
  EXPECT_FALSE(context.DispatchKeyEvent(ignored_release));

  // Async IME release events marked with kPropertyKeyboardImeHandledFlag
  // remain filtered while awaiting the fallback event.
  constexpr uint32_t kHandledState = ui::kPropertyKeyboardImeHandledFlag
                                     << ui::kPropertyKeyboardImeFlagOffset;
  ui::KeyEvent handled_release = MakeX11KeyEvent(
      ui::EventType::kKeyReleased, ui::VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
      ui::DomKey::DeadKeyFromCombiningCharacter(kCombiningAcute),
      kUnusedKeyCode, kHandledState);
  EXPECT_TRUE(context.DispatchKeyEvent(handled_release));
}

// Regression test for crbug.com/590038161: a KeyRelease that commits text must
// stay handled, otherwise InputMethodAuraLinux inserts the result with
// InsertText() even when TextInputType is NONE.
TEST(InputMethodContextImplGtkTest, KeyReleaseThatCommitsIsHandled) {
  base::test::TaskEnvironment task_environment;
  base::ScopedEnvironmentVariableOverride im_override("GTK_IM_MODULE",
                                                      "gtk-im-context-simple");
  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_NONE;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);

  // Type the hex sequence Ctrl+Shift+U, E, 9 with Ctrl and Shift held.
  constexpr uint32_t kCtrlShift = 0x1 | 0x4;  // ShiftMask | ControlMask
  struct {
    ui::KeyboardCode key_code;
    ui::DomCode dom_code;
    ui::DomKey dom_key;
    uint8_t hw_keycode;
  } const kHexKeys[] = {
      {ui::VKEY_U, ui::DomCode::US_U, ui::DomKey::FromCharacter('U'), 30},
      {ui::VKEY_E, ui::DomCode::US_E, ui::DomKey::FromCharacter('E'), 26},
      {ui::VKEY_9, ui::DomCode::DIGIT9, ui::DomKey::FromCharacter('('), 18},
  };
  for (const auto& key : kHexKeys) {
    EXPECT_TRUE(context.DispatchKeyEvent(
        MakeX11KeyEvent(ui::EventType::kKeyPressed, key.key_code, key.dom_code,
                        key.dom_key, key.hw_keycode, kCtrlShift)));
  }
  EXPECT_TRUE(delegate.committed_text().empty());

  // Releasing Shift ends the sequence and commits U+00E9.
  ui::KeyEvent shift_release = MakeX11KeyEvent(
      ui::EventType::kKeyReleased, ui::VKEY_SHIFT, ui::DomCode::SHIFT_LEFT,
      ui::DomKey::SHIFT, kShiftLeftKeyCode, kCtrlShift);
  EXPECT_TRUE(context.DispatchKeyEvent(shift_release));
  EXPECT_EQ(delegate.committed_text(), u"\u00e9");
}

// Regression test for crbug.com/40203824: GTK3's GtkIMContextSimple has an
// outdated built-in Compose table (Compose - A gives U+00C3 instead of U+0100),
// so compose sequences go through the system Compose table instead. Password
// fields always use GtkIMContextSimple, independent of the IM module in use.
TEST(InputMethodContextImplGtkTest, ComposeUsesXkbComposeTable) {
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner restore_keymap = MapUnusedKeyCode(kMultiKeySym);

  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);
  ASSERT_TRUE(context.xkb_composer_for_testing().SetComposeTableFromBuffer(
      "<Multi_key> <minus> <A> : \"\u0100\"\n"));

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_PASSWORD;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);

  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_UNKNOWN,
                      ui::DomCode::NONE, ui::DomKey::COMPOSE, kUnusedKeyCode)));
  EXPECT_TRUE(context.DispatchKeyEvent(MakeX11KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_OEM_MINUS, ui::DomCode::MINUS,
      ui::DomKey::FromCharacter('-'), kMinusKeyCode)));
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                      ui::DomKey::FromCharacter('A'), kKeyACode, kShiftMask)));
  EXPECT_EQ(delegate.committed_text(), u"\u0100");
}

// ibus/fcitx on X11 only turn IME off for NONE/PASSWORD, so a focused
// date/time picker sub-field must reach the GTK context as NONE.
TEST(InputMethodContextImplGtkTest, DateTimeFieldIsTreatedAsNone) {
  base::test::TaskEnvironment task_environment;
  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_DATE_TIME_FIELD;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);

  EXPECT_EQ(context.type_for_testing(), ui::TEXT_INPUT_TYPE_NONE);
}

// Regression test for crbug.com/40146869: input methods read and delete the
// text around the cursor with the "retrieve-surrounding" and
// "delete-surrounding" signals, which count Unicode characters.
TEST(InputMethodContextImplGtkTest, RetrieveAndDeleteSurrounding) {
  base::test::TaskEnvironment task_environment;
  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);
  GtkIMContext* gtk_context = context.gtk_context_for_testing();
  // GTK caches the default IM module, so select it on the context directly.
  GetGtkFunction<void (*)(GtkIMContext*, const char*)>(
      "gtk_im_multicontext_set_context_id")(gtk_context,
                                            "gtk-im-context-simple");

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_TEXT;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);

  // "a😀b" at offset 10 of the field, with the cursor before "b".
  context.SetSurroundingText(u"a\U0001F600b", gfx::Range(10, 14),
                             gfx::Range::InvalidRange(), gfx::Range(13));
  EXPECT_EQ(GetSurrounding(gtk_context),
            std::make_pair(std::string("a\U0001F600b"), 5));

  // Deleting one character before the cursor deletes the whole surrogate pair.
  gboolean handled = false;
  g_signal_emit_by_name(gtk_context, "delete-surrounding", -1, 1, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(delegate.deleted_before(), 2u);
  EXPECT_EQ(delegate.deleted_after(), 0u);

  // The deletion is reflected before the client reports the new text.
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string("ab"), 1));

  // A range that does not contain the cursor cannot be deleted.
  handled = true;
  g_signal_emit_by_name(gtk_context, "delete-surrounding", 1, 1, &handled);
  EXPECT_FALSE(handled);
}

TEST(InputMethodContextImplGtkTest, SurroundingTextTracksPreeditAndFocus) {
  base::test::TaskEnvironment task_environment;
  GtkUiPlatformStub platform;
  TestInputMethodContextDelegate delegate;
  InputMethodContextImplGtk context(&delegate, &platform);
  GtkIMContext* gtk_context = context.gtk_context_for_testing();
  GetGtkFunction<void (*)(GtkIMContext*, const char*)>(
      "gtk_im_multicontext_set_context_id")(gtk_context,
                                            "gtk-im-context-simple");

  ui::LinuxInputMethodContext::TextInputClientAttributes attrs;
  attrs.input_type = ui::TEXT_INPUT_TYPE_TEXT;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_NONE, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);
  context.SetSurroundingText(u"ab", gfx::Range(0, 2),
                             gfx::Range::InvalidRange(), gfx::Range(1));

  // Start a Ctrl+Shift+U hex preedit ("u", "uE", "uE9") between 'a' and 'b'.
  constexpr uint32_t kCtrlShift = 0x1 | 0x4;  // ShiftMask | ControlMask
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_U, ui::DomCode::US_U,
                      ui::DomKey::FromCharacter('U'), 30, kCtrlShift)));
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_E, ui::DomCode::US_E,
                      ui::DomKey::FromCharacter('E'), 26, kCtrlShift)));
  EXPECT_TRUE(context.DispatchKeyEvent(MakeX11KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_9, ui::DomCode::DIGIT9,
      ui::DomKey::FromCharacter('('), 18, kCtrlShift)));

  // Tracker includes the composition; GTK surrounding text excludes it.
  const std::u16string expected_with_preedit =
      context.predicted_state_for_testing().surrounding_text;
  EXPECT_EQ(expected_with_preedit.size(), 5u);
  EXPECT_EQ(context.predicted_state_for_testing().composition,
            gfx::Range(1, 4));
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string("ab"), 1));

  // Client reporting the composition text preserves the composition range.
  context.SetSurroundingText(expected_with_preedit, gfx::Range(0, 5),
                             gfx::Range(1, 4), gfx::Range(4));
  EXPECT_EQ(context.predicted_state_for_testing().composition,
            gfx::Range(1, 4));

  // Client reporting a different selection during composition (e.g. a CJK
  // conversion clause where Blink collapses selection or Textfield emphasizes
  // it) still preserves the composition range and excludes preedit from GTK.
  context.SetSurroundingText(expected_with_preedit, gfx::Range(0, 5),
                             gfx::Range(1, 4), gfx::Range(1));
  EXPECT_EQ(context.predicted_state_for_testing().composition,
            gfx::Range(1, 4));
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string("ab"), 1));

  // Deleting surrounding text while composing is rejected.
  gboolean handled = true;
  g_signal_emit_by_name(gtk_context, "delete-surrounding", -1, 1, &handled);
  EXPECT_FALSE(handled);

  // Releasing Shift commits U+00E9, replacing the composition (not appending).
  EXPECT_TRUE(context.DispatchKeyEvent(MakeX11KeyEvent(
      ui::EventType::kKeyReleased, ui::VKEY_SHIFT, ui::DomCode::SHIFT_LEFT,
      ui::DomKey::SHIFT, kShiftLeftKeyCode, kCtrlShift)));
  EXPECT_EQ(delegate.committed_text(), u"\u00e9");
  EXPECT_TRUE(context.predicted_state_for_testing().composition.is_empty());
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string("a\xC3\xA9"
                                                                    "b"),
                                                        3));

  // Canceling a preedit clears the composition and keeps committed text.
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_U, ui::DomCode::US_U,
                      ui::DomKey::FromCharacter('U'), 30, kCtrlShift)));
  EXPECT_FALSE(context.predicted_state_for_testing().composition.is_empty());
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                      ui::DomCode::ESCAPE, ui::DomKey::ESCAPE, 9)));
  EXPECT_TRUE(context.predicted_state_for_testing().composition.is_empty());
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string("a\xC3\xA9"
                                                                    "b"),
                                                        3));

  // Reset() cancels composition without dropping surrounding text.
  EXPECT_TRUE(context.DispatchKeyEvent(
      MakeX11KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_U, ui::DomCode::US_U,
                      ui::DomKey::FromCharacter('U'), 30, kCtrlShift)));
  EXPECT_FALSE(context.predicted_state_for_testing().composition.is_empty());
  context.Reset();
  EXPECT_TRUE(context.predicted_state_for_testing().composition.is_empty());

  // Focus change resets the tracker.
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_TEXT, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string(), 0));

  // Simple context (password/NONE) does not pollute the tracker.
  attrs.input_type = ui::TEXT_INPUT_TYPE_PASSWORD;
  context.UpdateFocus(/*has_client=*/true, ui::TEXT_INPUT_TYPE_TEXT, attrs,
                      ui::TextInputClient::FOCUS_REASON_OTHER);
  context.SetSurroundingText(u"secret", gfx::Range(0, 6),
                             gfx::Range::InvalidRange(), gfx::Range(6));
  g_signal_emit_by_name(context.gtk_simple_context_for_testing(), "commit",
                        "x");
  EXPECT_TRUE(context.predicted_state_for_testing().surrounding_text.empty());
  EXPECT_EQ(GetSurrounding(context.gtk_simple_context_for_testing()),
            std::make_pair(std::string(), -1));
  EXPECT_EQ(GetSurrounding(gtk_context), std::make_pair(std::string(), -1));
}

}  // namespace gtk
