// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/ime/linux/input_method_auralinux.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/singleton.h"
#include "base/notimplemented.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/dummy_text_input_client.h"
#include "ui/base/ime/ime_key_event_dispatcher.h"
#include "ui/base/ime/init/input_method_initializer.h"
#include "ui/base/ime/linux/linux_input_method_context_factory.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/virtual_keyboard_controller_stub.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/events/ozone/events_ozone.h"

namespace ui {
namespace {

const char16_t kActionCommit = L'C';
const char16_t kActionCompositionStart = L'S';
const char16_t kActionCompositionUpdate = L'U';
const char16_t kActionCompositionEnd = L'E';

class TestResult {
 public:
  static TestResult* GetInstance() {
    return base::Singleton<TestResult>::get();
  }

  void RecordAction(const std::u16string& action) {
    recorded_actions_.push_back(action);
  }

  void ExpectAction(const std::string& action) {
    expected_actions_.push_back(base::ASCIIToUTF16(action));
  }

  void Verify() {
    size_t len = recorded_actions_.size();
    size_t len_exp = expected_actions_.size();
    EXPECT_EQ(len_exp, len);
    for (size_t i = 0; i < len; i++)
      EXPECT_EQ(expected_actions_[i], recorded_actions_[i]);
    recorded_actions_.clear();
    expected_actions_.clear();
  }

 private:
  std::vector<std::u16string> recorded_actions_;
  std::vector<std::u16string> expected_actions_;
};

class LinuxInputMethodContextForTesting : public LinuxInputMethodContext {
 public:
  explicit LinuxInputMethodContextForTesting(
      LinuxInputMethodContextDelegate* delegate)
      : delegate_(delegate), is_sync_mode_(false), eat_key_(false) {}

  LinuxInputMethodContextForTesting(const LinuxInputMethodContextForTesting&) =
      delete;
  LinuxInputMethodContextForTesting& operator=(
      const LinuxInputMethodContextForTesting&) = delete;

  void SetSyncMode(bool is_sync_mode) { is_sync_mode_ = is_sync_mode; }
  void SetEatKey(bool eat_key) { eat_key_ = eat_key; }
  void SetUsesKeylessCommits(bool uses) { uses_keyless_commits_ = uses; }

  bool SynthesizeKeylessCommitPress(std::optional<char16_t> ch,
                                    KeyEvent* event) const override {
    if (!uses_keyless_commits_) {
      return false;
    }
    const auto key = ch ? DomKey::FromCharacter(*ch) : DomKey::PROCESS;
    const auto code = ch ? UsLayoutDomKeyToDomCode(key) : DomCode::NONE;
    const int flags = (ch && code != DomCode::NONE &&
                       DomCodeToUsLayoutCharacter(code, EF_NONE) != *ch)
                          ? EF_SHIFT_DOWN
                          : EF_NONE;
    *event =
        KeyEvent(EventType::kKeyPressed,
                 ch ? DomCodeToUsLayoutKeyboardCode(code) : VKEY_PROCESSKEY,
                 code, flags, key, EventTimeForNow());
    return true;
  }

  void AddCommitAction(const std::string& text) {
    actions_.push_back(u"C:" + base::ASCIIToUTF16(text));
  }

  void AddCompositionUpdateAction(const std::string& text) {
    actions_.push_back(u"U:" + base::ASCIIToUTF16(text));
  }

  void AddCompositionStartAction() { actions_.push_back(u"S"); }

  void AddCompositionEndAction() { actions_.push_back(u"E"); }

  VirtualKeyboardController* GetVirtualKeyboardController() override {
    return &virtual_keyboard_controller_;
  }

  TextInputType input_type() const { return attributes_.input_type; }
  TextInputMode input_mode() const { return attributes_.input_mode; }
  uint32_t input_flags() const { return attributes_.flags; }
  bool should_do_learning() const { return attributes_.should_do_learning; }
  bool can_compose_inline() const { return attributes_.can_compose_inline; }
  TextInputClient* old_client() { return old_client_; }
  TextInputClient* new_client() { return new_client_; }
  void DropClients() {
    new_client_ = nullptr;
    old_client_ = nullptr;
  }

 protected:
  bool DispatchKeyEvent(const ui::KeyEvent& key_event) override {
    if (!is_sync_mode_) {
      actions_.clear();
      return eat_key_;
    }

    for (const auto& action : actions_) {
      std::vector<std::u16string> parts =
          base::SplitString(action, std::u16string(1, ':'),
                            base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
      char16_t id = parts[0][0];
      std::u16string param;
      if (parts.size() > 1)
        param = parts[1];
      if (id == kActionCommit) {
        delegate_->OnCommit(param);
      } else if (id == kActionCompositionStart) {
        delegate_->OnPreeditStart();
      } else if (id == kActionCompositionUpdate) {
        CompositionText comp;
        comp.text = param;
        delegate_->OnPreeditChanged(comp);
      } else if (id == kActionCompositionEnd) {
        delegate_->OnPreeditEnd();
      }
    }

    actions_.clear();
    return eat_key_;
  }

  bool IsPeekKeyEvent(const ui::KeyEvent& key_event) override {
    return !(GetKeyboardImeFlags(key_event) & kPropertyKeyboardImeIgnoredFlag);
  }

  void Reset() override {}

  void WillUpdateFocus(TextInputClient* old_client,
                       TextInputClient* new_client) override {
    old_client_ = old_client;
    new_client_ = new_client;
  }

  void UpdateFocus(bool has_client,
                   TextInputType old_type,
                   const TextInputClientAttributes& new_client_attributes,
                   ui::TextInputClient::FocusReason reason) override {
    attributes_ = new_client_attributes;
  }

  void SetCursorLocation(const gfx::Rect& rect) override {
    cursor_position_ = rect;
  }

  void SetSurroundingText(const std::u16string& text,
                          const gfx::Range& text_range,
                          const gfx::Range& composition_range,
                          const gfx::Range& selection_range) override {
    TestResult::GetInstance()->RecordAction(u"surroundingtext:" + text);
    TestResult::GetInstance()->RecordAction(base::ASCIIToUTF16(
        base::StringPrintf("textrangestart:%zu", text_range.start())));
    TestResult::GetInstance()->RecordAction(base::ASCIIToUTF16(
        base::StringPrintf("textrangeend:%zu", text_range.end())));
    TestResult::GetInstance()->RecordAction(
        base::ASCIIToUTF16(base::StringPrintf("compositionrangestart:%zu",
                                              composition_range.start())));
    TestResult::GetInstance()->RecordAction(
        base::ASCIIToUTF16(base::StringPrintf("compositionrangeend:%zu",
                                              composition_range.end())));
    TestResult::GetInstance()->RecordAction(
        base::ASCIIToUTF16(base::StringPrintf("selectionrangestart:%zu",
                                              selection_range.start())));
    TestResult::GetInstance()->RecordAction(base::ASCIIToUTF16(
        base::StringPrintf("selectionrangeend:%zu", selection_range.end())));
  }

 private:
  raw_ptr<LinuxInputMethodContextDelegate> delegate_;
  VirtualKeyboardControllerStub virtual_keyboard_controller_;
  std::vector<std::u16string> actions_;
  bool is_sync_mode_;
  bool eat_key_;
  bool uses_keyless_commits_ = false;
  gfx::Rect cursor_position_;
  TextInputClientAttributes attributes_;
  raw_ptr<TextInputClient, DanglingUntriaged> old_client_ = nullptr;
  raw_ptr<TextInputClient, DanglingUntriaged> new_client_ = nullptr;
};

class InputMethodDelegateForTesting : public ImeKeyEventDispatcher {
 public:
  InputMethodDelegateForTesting() {}

  InputMethodDelegateForTesting(const InputMethodDelegateForTesting&) = delete;
  InputMethodDelegateForTesting& operator=(
      const InputMethodDelegateForTesting&) = delete;

  ~InputMethodDelegateForTesting() override {}

  ui::EventDispatchDetails DispatchKeyEventPostIME(
      ui::KeyEvent* key_event) override {
    std::string action;
    switch (key_event->type()) {
      case EventType::kKeyPressed:
        action = "keydown:";
        break;
      case EventType::kKeyReleased:
        action = "keyup:";
        break;
      default:
        break;
    }
    action += base::NumberToString(key_event->key_code());
    TestResult::GetInstance()->RecordAction(base::ASCIIToUTF16(action));
    dispatched_key_events_.push_back(*key_event);
    return ui::EventDispatchDetails();
  }

  std::vector<ui::KeyEvent> TakeDispatchedKeyEvents() {
    return std::move(dispatched_key_events_);
  }

 private:
  std::vector<ui::KeyEvent> dispatched_key_events_;
};

class TextInputClientForTesting : public DummyTextInputClient {
 public:
  explicit TextInputClientForTesting(TextInputType text_input_type)
      : DummyTextInputClient(text_input_type) {}

  std::u16string composition_text;
  gfx::Range text_range;
  gfx::Range composition_range;
  gfx::Range selection_range;
  std::u16string surrounding_text;

  std::optional<gfx::Rect> caret_not_in_rect;

  bool can_compose_inline = false;
  int text_input_flags = TEXT_INPUT_FLAG_NONE;

 protected:
  int GetTextInputFlags() const override { return text_input_flags; }
  bool CanComposeInline() const override { return can_compose_inline; }

  void SetCompositionText(const CompositionText& composition) override {
    // TODO(crbug.com/40276085) According to the documentation for
    // SetCompositionText, if there is no composition, any existing text
    // selection should be deleted.
    composition_text = composition.text;
    TestResult::GetInstance()->RecordAction(u"compositionstart");
    TestResult::GetInstance()->RecordAction(u"compositionupdate:" +
                                            composition.text);
  }

  bool HasCompositionText() const override { return !composition_text.empty(); }

  size_t ConfirmCompositionText(bool keep_selection) override {
    // TODO(b/134473433) Modify this function so that when keep_selection is
    // true, the selection is not changed when text committed
    if (keep_selection) {
      NOTIMPLEMENTED_LOG_ONCE();
    }
    TestResult::GetInstance()->RecordAction(u"compositionend");
    TestResult::GetInstance()->RecordAction(u"textinput:" + composition_text);
    const size_t composition_text_length = composition_text.length();
    composition_text.clear();
    return composition_text_length;
  }

  void ClearCompositionText() override {
    TestResult::GetInstance()->RecordAction(u"compositionend");
    composition_text.clear();
  }

  void InsertText(
      const std::u16string& text,
      TextInputClient::InsertTextCursorBehavior cursor_behavior) override {
    if (HasCompositionText()) {
      TestResult::GetInstance()->RecordAction(u"compositionend");
    }
    TestResult::GetInstance()->RecordAction(u"textinput:" + text);
    composition_text.clear();
  }

  void InsertChar(const ui::KeyEvent& event) override {
    TestResult::GetInstance()->RecordAction(
        u"keypress:" + base::ASCIIToUTF16(base::NumberToString(
                           static_cast<uint16_t>(event.GetCharacter()))));
  }

  bool GetTextRange(gfx::Range* range) const override {
    *range = text_range;
    return true;
  }
  bool GetCompositionTextRange(gfx::Range* range) const override {
    *range = composition_range;
    return true;
  }
  bool GetEditableSelectionRange(gfx::Range* range) const override {
    *range = selection_range;
    return true;
  }
  bool GetTextFromRange(const gfx::Range& range,
                        std::u16string* text) const override {
    if (surrounding_text.empty())
      return false;
    *text = surrounding_text.substr(range.GetMin(), range.length());
    return true;
  }

  void EnsureCaretNotInRect(const gfx::Rect& rect) override {
    caret_not_in_rect = rect;
  }

  void InsertImage(const GURL& url) override {
    TestResult::GetInstance()->RecordAction(u"insertimage");
  }

  void DispatchSynthesizedKeyEvent(ui::KeyEvent* key_event) override {
    std::string prefix =
        key_event->type() == EventType::kKeyPressed ? "keydown:" : "keyup:";
    TestResult::GetInstance()->RecordAction(base::ASCIIToUTF16(
        prefix + base::NumberToString(key_event->key_code())));
    synthesized_key_events_.push_back(*key_event);
  }

 public:
  std::vector<ui::KeyEvent> TakeSynthesizedKeyEvents() {
    return std::move(synthesized_key_events_);
  }

 private:
  std::vector<ui::KeyEvent> synthesized_key_events_;
};

class InputMethodAuraLinuxTest : public testing::Test {
 public:
  InputMethodAuraLinuxTest(const InputMethodAuraLinuxTest&) = delete;
  InputMethodAuraLinuxTest& operator=(const InputMethodAuraLinuxTest&) = delete;

  void InstallFirstClient(TextInputClientForTesting* client) {
    input_method_auralinux_->SetFocusedTextInputClient(client);
    input_method_auralinux_->OnTextInputTypeChanged(client);
  }

  // Used for removing dangling references before locals go out of scope.
  void RemoveLastClient(TextInputClientForTesting* client) {
    input_method_auralinux_->DetachTextInputClient(client);
    context_->DropClients();
  }

 protected:
  InputMethodAuraLinuxTest() {
    GetInputMethodContextFactoryForTest() =
        base::BindRepeating([](LinuxInputMethodContextDelegate* delegate)
                                -> std::unique_ptr<LinuxInputMethodContext> {
          return std::make_unique<LinuxInputMethodContextForTesting>(delegate);
        });
    test_result_ = TestResult::GetInstance();
  }
  ~InputMethodAuraLinuxTest() override {
    ShutdownInputMethodForTesting();
    test_result_ = nullptr;
  }

  void SetUp() override {
    delegate_ = std::make_unique<InputMethodDelegateForTesting>();
    input_method_auralinux_ = std::make_unique<InputMethodAuraLinux>(
        delegate_.get(), gfx::kNullAcceleratedWidget);
    input_method_auralinux_->OnFocus();
    context_ = static_cast<LinuxInputMethodContextForTesting*>(
        input_method_auralinux_->GetContextForTesting());
  }

  void TearDown() override {
    context_->SetSyncMode(false);
    context_->SetEatKey(false);
    context_ = nullptr;
    input_method_auralinux_.reset();
    delegate_.reset();
  }

  std::unique_ptr<InputMethodDelegateForTesting> delegate_;
  std::unique_ptr<InputMethodAuraLinux> input_method_auralinux_;
  raw_ptr<LinuxInputMethodContextForTesting> context_ = nullptr;
  raw_ptr<TestResult> test_result_;
};

TEST_F(InputMethodAuraLinuxTest, BasicSyncModeTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCommitAction("a");

  auto client1 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client1.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');

  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  input_method_auralinux_->DetachTextInputClient(client1.get());

  auto client2 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_PASSWORD);
  context_->SetEatKey(false);

  input_method_auralinux_->SetFocusedTextInputClient(client2.get());
  input_method_auralinux_->OnTextInputTypeChanged(client2.get());
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  RemoveLastClient(client2.get());
}

TEST_F(InputMethodAuraLinuxTest, BasicAsyncModeTest) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client1 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client1.get());
  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnCommit(u"a");

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnCommit(u"foo");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:foo");
  test_result_->Verify();

  input_method_auralinux_->DetachTextInputClient(client1.get());
  auto client2 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_PASSWORD);
  context_->SetEatKey(false);

  input_method_auralinux_->SetFocusedTextInputClient(client2.get());
  input_method_auralinux_->OnTextInputTypeChanged(client2.get());
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  RemoveLastClient(client2.get());
}

TEST_F(InputMethodAuraLinuxTest, IBusUSTest) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());
  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  // IBus mutes the key down.
  test_result_->Verify();

  // IBus simulates a faked key down and handle it in sync mode.
  context_->SetSyncMode(true);
  context_->AddCommitAction("a");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  // IBus does NOT handle the key up.
  context_->SetEatKey(false);
  KeyEvent key_up(EventType::kKeyReleased, VKEY_A, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);

  test_result_->ExpectAction("keyup:65");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, IBusPinyinTest) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());
  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);

  // IBus issues a standalone set_composition action.
  input_method_auralinux_->OnPreeditStart();
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  // IBus issues a commit text with composition after muting the space key down.
  KeyEvent key_up(EventType::kKeyReleased, VKEY_SPACE, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);

  input_method_auralinux_->OnPreeditEnd();
  input_method_auralinux_->OnCommit(u"A");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:A");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, FcitxPinyinTest) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());
  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnPreeditStart();

  // Typing return issues a commit, then preedit end.
  // When input characters with fcitx+chinese, there has no
  // composing text and no composition updated.
  // So do nothing here is to emulate the fcitx+chinese input.
  KeyEvent key_up(EventType::kKeyReleased, VKEY_RETURN, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);

  input_method_auralinux_->OnCommit(u"a");
  input_method_auralinux_->OnPreeditEnd();

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, Fcitx5PinyinTest) {
  // Fcitx5 performance is consistent with ibus.
  // The composition is updated when input characters.
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());
  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnPreeditStart();

  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  // Typing return issues a commit, followed by preedit change (to make
  // composition empty), then preedit end.
  KeyEvent key_up(EventType::kKeyReleased, VKEY_RETURN, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);

  input_method_auralinux_->OnCommit(u"a");
  comp.text = u"";
  input_method_auralinux_->OnPreeditChanged(comp);
  input_method_auralinux_->OnPreeditEnd();

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:a");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, JapaneseCommit) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());
  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);

  // IBus issues a standalone set_composition action.
  input_method_auralinux_->OnPreeditStart();
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  // IBus issues a commit text with composition after muting the space key down.
  // Typing return issues a commit, followed by preedit change (to make
  // composition empty), then preedit end.
  KeyEvent key_up(EventType::kKeyPressed, VKEY_RETURN, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);

  input_method_auralinux_->OnCommit(u"a");
  comp.text = u"";
  input_method_auralinux_->OnPreeditChanged(comp);
  input_method_auralinux_->OnPreeditEnd();

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:a");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, EmptyCommit) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnPreeditStart();
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"");
  comp.text = u"";
  input_method_auralinux_->OnPreeditChanged(comp);
  input_method_auralinux_->OnPreeditEnd();

  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

// crbug.com/463491
void DeadKeyTest(TextInputType text_input_type,
                 InputMethodAuraLinux* input_method_auralinux,
                 LinuxInputMethodContextForTesting* context,
                 TestResult* test_result) {
  context->SetSyncMode(true);
  context->SetEatKey(true);

  auto client = std::make_unique<TextInputClientForTesting>(text_input_type);
  input_method_auralinux->SetFocusedTextInputClient(client.get());
  input_method_auralinux->OnTextInputTypeChanged(client.get());

  constexpr int32_t kCombiningGraveAccent = 0x0300;
  {
    KeyEvent dead_key(
        EventType::kKeyPressed, VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
        /* flags= */ 0,
        DomKey::DeadKeyFromCombiningCharacter(kCombiningGraveAccent),
        base::TimeTicks());
    input_method_auralinux->DispatchKeyEvent(&dead_key);
  }

  // Do not filter release key event.
  context->SetEatKey(false);
  {
    KeyEvent dead_key(
        EventType::kKeyReleased, VKEY_OEM_4, ui::DomCode::BRACKET_LEFT,
        /* flags= */ 0,
        DomKey::DeadKeyFromCombiningCharacter(kCombiningGraveAccent),
        base::TimeTicks());
    input_method_auralinux->DispatchKeyEvent(&dead_key);
  }

  // The single quote key is muted.
  test_result->ExpectAction("keydown:219");
  test_result->ExpectAction("keyup:219");
  test_result->Verify();

  // Reset to filter press key again.
  context->SetEatKey(true);

  context->AddCommitAction("X");
  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux->DispatchKeyEvent(&key);

  // The following A key generates the accent key: á.
  test_result->ExpectAction("keydown:65");
  test_result->ExpectAction("keypress:88");
  test_result->Verify();

  // Remove dangling references before locals go out of scope.
  input_method_auralinux->DetachTextInputClient(client.get());
  context->DropClients();
}

TEST_F(InputMethodAuraLinuxTest, DeadKeyTest) {
  DeadKeyTest(TEXT_INPUT_TYPE_TEXT, input_method_auralinux_.get(), context_,
              test_result_);
}

TEST_F(InputMethodAuraLinuxTest, DeadKeyTestTypeNone) {
  DeadKeyTest(TEXT_INPUT_TYPE_NONE, input_method_auralinux_.get(), context_,
              test_result_);
}

// Wayland may send both a peek key event and a key event for key events not
// consumed by IME. In that case, the peek key should not be dispatched.
TEST_F(InputMethodAuraLinuxTest, MockWaylandEventsTest) {
  KeyEvent peek_key(EventType::kKeyPressed, VKEY_TAB, 0);
  input_method_auralinux_->DispatchKeyEvent(&peek_key);
  // No expected action for peek key events.
  test_result_->Verify();

  KeyEvent key(EventType::kKeyPressed, VKEY_TAB, 0);
  SetKeyboardImeFlags(&key, kPropertyKeyboardImeIgnoredFlag);
  input_method_auralinux_->DispatchKeyEvent(&key);
  test_result_->ExpectAction("keydown:9");
  test_result_->Verify();
}

TEST_F(InputMethodAuraLinuxTest, MultiCommitsTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCommitAction("a");
  context_->AddCommitAction("b");
  context_->AddCommitAction("c");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key(EventType::kKeyPressed, VKEY_A, 0);
  key.set_character(L'a');
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:abc");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, MixedCompositionAndCommitTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCommitAction("a");
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("b");
  context_->AddCommitAction("c");
  context_->AddCompositionUpdateAction("d");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:ac");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:d");
  test_result_->Verify();

  context_->AddCommitAction("e");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:e");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, CompositionEndWithoutCommitTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("a");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->AddCompositionEndAction();
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, CompositionEndWithEmptyCommitTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("a");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->AddCompositionEndAction();
  context_->AddCommitAction("");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, CompositionEndWithCommitTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("a");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->AddCompositionEndAction();
  context_->AddCommitAction("b");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  // Verifies single char commit under composition mode will call InsertText
  // intead of InsertChar.
  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:b");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, CompositionUpdateWithCommitTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("a");
  context_->AddCommitAction("b");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:b");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  // crbug.com/513124.
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCommitAction("c");
  context_->AddCompositionUpdateAction("");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:c");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, MixedAsyncAndSyncTest) {
  context_->SetSyncMode(false);
  context_->SetEatKey(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->SetSyncMode(true);
  context_->AddCompositionEndAction();
  context_->AddCommitAction("b");

  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:b");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, MixedSyncAndAsyncTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionStartAction();
  context_->AddCompositionUpdateAction("a");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'a');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->SetSyncMode(false);

  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);
  input_method_auralinux_->OnCommit(u"b");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:b");
  test_result_->Verify();

  context_->SetSyncMode(true);
  context_->AddCommitAction("c");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:99");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, ReleaseKeyTest) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);
  context_->AddCompositionUpdateAction("a");

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  KeyEvent key_new(EventType::kKeyPressed, VKEY_A, 0);
  key_new.set_character(L'A');
  KeyEvent key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->SetEatKey(false);
  context_->AddCommitAction("b");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:b");
  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:65");
  test_result_->Verify();

  context_->AddCommitAction("c");
  key = key_new;
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("textinput:c");
  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:65");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, ReleaseKeyTest_PeekKey) {
  context_->SetSyncMode(true);
  context_->SetEatKey(true);

  KeyEvent key(EventType::kKeyReleased, VKEY_A, 0);
  key.set_character(L'A');
  input_method_auralinux_->DispatchKeyEvent(&key);

  test_result_->ExpectAction("keyup:65");
  test_result_->Verify();
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_NoSelectionTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->selection_range = gfx::Range(3, 3);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:3");
  test_result_->ExpectAction("selectionrangeend:3");
  test_result_->Verify();

  input_method_auralinux_->DetachTextInputClient(client.get());
  context_->DropClients();
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_SelectionTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->selection_range = gfx::Range(2, 5);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:2");
  test_result_->ExpectAction("selectionrangeend:5");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_NoCompositionTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->composition_range = gfx::Range(3, 3);
  client->selection_range = gfx::Range(2, 5);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:3");
  test_result_->ExpectAction("compositionrangeend:3");
  test_result_->ExpectAction("selectionrangestart:2");
  test_result_->ExpectAction("selectionrangeend:5");
  test_result_->Verify();

  input_method_auralinux_->DetachTextInputClient(client.get());
  context_->DropClients();
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_CompositionTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->composition_range = gfx::Range(2, 5);
  client->selection_range = gfx::Range(3, 5);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:2");
  test_result_->ExpectAction("compositionrangeend:5");
  test_result_->ExpectAction("selectionrangestart:3");
  test_result_->ExpectAction("selectionrangeend:5");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

// Committing the composition internally (e.g. by a mouse click in the text
// field) leaves the text and selection unchanged but clears the composition.
// The surrounding text must be sent again, since the input method context
// treats composition text differently (crbug.com/353915732).
TEST_F(InputMethodAuraLinuxTest, SurroundingText_CompositionCanceled) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abc";
  client->text_range = gfx::Range(0, 3);
  client->composition_range = gfx::Range(0, 3);
  client->selection_range = gfx::Range(3, 3);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abc");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:3");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:3");
  test_result_->ExpectAction("selectionrangestart:3");
  test_result_->ExpectAction("selectionrangeend:3");
  test_result_->Verify();

  input_method_auralinux_->CancelComposition(client.get());
  client->composition_range = gfx::Range::InvalidRange();
  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:abc");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:3");
  test_result_->ExpectAction(base::StringPrintf(
      "compositionrangestart:%zu", gfx::Range::InvalidRange().start()));
  test_result_->ExpectAction(base::StringPrintf(
      "compositionrangeend:%zu", gfx::Range::InvalidRange().end()));
  test_result_->ExpectAction("selectionrangestart:3");
  test_result_->ExpectAction("selectionrangeend:3");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_PartialText) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdefghij";
  client->text_range = gfx::Range(5, 10);
  client->selection_range = gfx::Range(7, 9);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());

  test_result_->ExpectAction("surroundingtext:fghij");
  test_result_->ExpectAction("textrangestart:5");
  test_result_->ExpectAction("textrangeend:10");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:7");
  test_result_->ExpectAction("selectionrangeend:9");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, SurroundingText_PasswordTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_PASSWORD);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->selection_range = gfx::Range(3, 3);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->Verify();

  client->text_input_type_ = TEXT_INPUT_TYPE_TEXT;
  client->text_input_flags = TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD;
  input_method_auralinux_->OnTextInputTypeChanged(client.get());
  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_PASSWORD);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->Verify();

  client->text_input_flags = TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD;
  input_method_auralinux_->OnTextInputTypeChanged(client.get());
  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_PASSWORD);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->Verify();

  client->text_input_type_ = TEXT_INPUT_TYPE_NONE;
  client->text_input_flags = TEXT_INPUT_FLAG_NONE;
  input_method_auralinux_->OnTextInputTypeChanged(client.get());
  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_NONE);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->Verify();

  client->text_input_type_ = TEXT_INPUT_TYPE_TEXT;
  input_method_auralinux_->OnTextInputTypeChanged(client.get());
  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_TEXT);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:3");
  test_result_->ExpectAction("selectionrangeend:3");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, SetPreeditRegionSingleCharTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"a";
  client->text_range = gfx::Range(0, 1);
  client->selection_range = gfx::Range(1, 1);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  input_method_auralinux_->OnSetPreeditRegion(client->text_range,
                                              std::vector<ImeTextSpan>());

  test_result_->ExpectAction("surroundingtext:a");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:1");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:1");
  test_result_->ExpectAction("selectionrangeend:1");

  input_method_auralinux_->OnCommit(u"a");

  // Verifies single char commit under composition mode will call InsertText
  // instead of InsertChar.
  test_result_->ExpectAction("textinput:a");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, SetPreeditRegionCompositionEndTest) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  input_method_auralinux_->OnCommit(u"a");

  // Without a non-process key press event, InsertText is used rather than
  // InsertChar.
  test_result_->ExpectAction("textinput:a");

  client->surrounding_text = u"a";
  client->text_range = gfx::Range(0, 1);
  client->selection_range = gfx::Range(1, 1);

  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  input_method_auralinux_->OnSetPreeditRegion(client->text_range,
                                              std::vector<ImeTextSpan>());

  test_result_->ExpectAction("surroundingtext:a");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:1");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:1");
  test_result_->ExpectAction("selectionrangeend:1");

  CompositionText comp;
  comp.text = u"";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("compositionend");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

// Text committed without a preceding key event on a keyless backend (such as
// Wayland text-input-v3) delivers synthesized keydown/keyup directly to the
// TextInputClient, bypassing DispatchKeyEventPostIME.
TEST_F(InputMethodAuraLinuxTest, AsyncCommitWithoutKeyEvent) {
  context_->SetSyncMode(false);
  context_->SetUsesKeylessCommits(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  input_method_auralinux_->OnCommit(u"a");

  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->ExpectAction("keyup:65");
  test_result_->Verify();
  EXPECT_TRUE(delegate_->TakeDispatchedKeyEvents().empty());

  std::vector<ui::KeyEvent> events = client->TakeSynthesizedKeyEvents();
  ASSERT_EQ(2u, events.size());
  for (const ui::KeyEvent& event : events) {
    EXPECT_EQ(ui::VKEY_A, event.key_code());
    EXPECT_EQ(ui::DomCode::US_A, event.code());
    EXPECT_EQ(ui::DomKey::FromCharacter('a'), event.GetDomKey());
    EXPECT_EQ(ui::EF_NONE, event.flags());
    EXPECT_FALSE(event.time_stamp().is_null());
  }
  EXPECT_EQ(ui::EventType::kKeyPressed, events[0].type());
  EXPECT_EQ(ui::EventType::kKeyReleased, events[1].type());

  // Shifted printable characters include EF_SHIFT_DOWN.
  input_method_auralinux_->OnCommit(u"?");

  test_result_->ExpectAction("keydown:191");
  test_result_->ExpectAction("keypress:63");
  test_result_->ExpectAction("keyup:191");
  test_result_->Verify();

  events = client->TakeSynthesizedKeyEvents();
  ASSERT_EQ(2u, events.size());
  EXPECT_EQ(ui::DomCode::SLASH, events[0].code());
  EXPECT_EQ(ui::VKEY_OEM_2, events[0].key_code());
  EXPECT_EQ(ui::EF_SHIFT_DOWN, events[0].flags());

  input_method_auralinux_->OnCommit(u"foo");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:foo");
  test_result_->ExpectAction("keyup:229");
  test_result_->Verify();

  events = client->TakeSynthesizedKeyEvents();
  ASSERT_EQ(2u, events.size());
  for (const ui::KeyEvent& event : events) {
    EXPECT_EQ(ui::DomCode::NONE, event.code());
    EXPECT_EQ(ui::DomKey::PROCESS, event.GetDomKey());
    EXPECT_EQ(ui::EF_NONE, event.flags());
  }

  // A character without a key on a US layout keeps its key but has no code.
  input_method_auralinux_->OnCommit(u"\u00e9");

  test_result_->ExpectAction("keydown:0");
  test_result_->ExpectAction("keypress:233");
  test_result_->ExpectAction("keyup:0");
  test_result_->Verify();

  events = client->TakeSynthesizedKeyEvents();
  ASSERT_EQ(2u, events.size());
  EXPECT_EQ(ui::DomCode::NONE, events[0].code());
  EXPECT_EQ(ui::DomKey::FromCharacter(0xe9), events[0].GetDomKey());

  // Control characters get key code 229 and go through InsertText.
  input_method_auralinux_->OnCommit(u"\t");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:\t");
  test_result_->ExpectAction("keyup:229");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"\r");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("textinput:\r");
  test_result_->ExpectAction("keyup:229");
  test_result_->Verify();
  client->TakeSynthesizedKeyEvents();

  // A composition that is committed without key events uses key code 229.
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"A");

  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:A");
  test_result_->ExpectAction("keyup:229");
  test_result_->Verify();

  // Subsequent single-char commits still produce keypress after composition.
  input_method_auralinux_->OnCommit(u"b");

  test_result_->ExpectAction("keydown:66");
  test_result_->ExpectAction("keypress:98");
  test_result_->ExpectAction("keyup:66");
  test_result_->Verify();

  // Cancelling preedit to empty also resets composition_changed_.
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  comp.text = u"";
  input_method_auralinux_->OnPreeditChanged(comp);
  test_result_->ExpectAction("compositionend");
  input_method_auralinux_->OnCommit(u"c");
  test_result_->ExpectAction("keydown:67");
  test_result_->ExpectAction("keypress:99");
  test_result_->ExpectAction("keyup:67");
  test_result_->Verify();
  client->TakeSynthesizedKeyEvents();

  // Filtered kKeyPressed -> unfiltered kKeyReleased -> OnCommit("a") preserves
  // the pending key press and does not synthesize a duplicate keyup.
  context_->SetEatKey(true);
  KeyEvent key_down(EventType::kKeyPressed, VKEY_A, DomCode::US_A, EF_NONE,
                    DomKey::FromCharacter('a'), EventTimeForNow());
  input_method_auralinux_->DispatchKeyEvent(&key_down);
  context_->SetEatKey(false);
  KeyEvent key_up(EventType::kKeyReleased, VKEY_A, DomCode::US_A, EF_NONE,
                  DomKey::FromCharacter('a'), EventTimeForNow());
  input_method_auralinux_->DispatchKeyEvent(&key_up);
  test_result_->ExpectAction("keyup:65");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"a");
  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();
  EXPECT_TRUE(client->TakeSynthesizedKeyEvents().empty());

  // Filtered kKeyPressed -> OnPreeditChanged -> kKeyReleased -> OnCommit("")
  // -> OnCommit("A") does not synthesize duplicate key events.
  context_->SetEatKey(true);
  key_down = KeyEvent(EventType::kKeyPressed, VKEY_A, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_down);
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);
  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  context_->SetEatKey(false);
  key_up = KeyEvent(EventType::kKeyReleased, VKEY_A, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_up);
  test_result_->ExpectAction("keyup:65");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"");
  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:");
  test_result_->Verify();

  input_method_auralinux_->OnCommit(u"A");
  test_result_->ExpectAction("textinput:A");
  test_result_->Verify();

  // Focus change resets ime_filtered_key_event_dispatched_.
  context_->SetEatKey(true);
  key_down = KeyEvent(EventType::kKeyPressed, VKEY_A, 0);
  input_method_auralinux_->DispatchKeyEvent(&key_down);
  input_method_auralinux_->OnPreeditChanged(comp);
  input_method_auralinux_->OnPreeditEnd();
  test_result_->ExpectAction("keydown:229");
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->ExpectAction("compositionend");
  test_result_->Verify();

  auto client2 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  input_method_auralinux_->SetFocusedTextInputClient(client2.get());
  input_method_auralinux_->OnTextInputTypeChanged(client2.get());
  input_method_auralinux_->OnCommit(u"d");
  test_result_->ExpectAction("keydown:68");
  test_result_->ExpectAction("keypress:100");
  test_result_->ExpectAction("keyup:68");
  test_result_->Verify();

  RemoveLastClient(client2.get());
}

TEST_F(InputMethodAuraLinuxTest, AsyncCommitWithoutKeyEventLifecycle) {
  context_->SetSyncMode(false);
  context_->SetUsesKeylessCommits(true);

  // Changing focus or destroying InputMethodAuraLinux during synthesized
  // keydown or InsertChar drops remaining steps cleanly without UAF.
  class CallbackClient : public TextInputClientForTesting {
   public:
    CallbackClient(base::OnceClosure on_keydown, base::OnceClosure on_insert)
        : TextInputClientForTesting(TEXT_INPUT_TYPE_TEXT),
          on_keydown_(std::move(on_keydown)),
          on_insert_(std::move(on_insert)) {}
    void DispatchSynthesizedKeyEvent(ui::KeyEvent* key_event) override {
      TextInputClientForTesting::DispatchSynthesizedKeyEvent(key_event);
      if (key_event->type() == EventType::kKeyPressed && on_keydown_) {
        std::move(on_keydown_).Run();
      }
    }
    void InsertChar(const ui::KeyEvent& event) override {
      TextInputClientForTesting::InsertChar(event);
      if (on_insert_) {
        std::move(on_insert_).Run();
      }
    }

   private:
    base::OnceClosure on_keydown_;
    base::OnceClosure on_insert_;
  };

  auto next_client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  auto keydown_switching_client = std::make_unique<CallbackClient>(
      base::BindOnce(
          [](InputMethodAuraLinux* im, TextInputClientForTesting* next) {
            im->SetFocusedTextInputClient(next);
          },
          input_method_auralinux_.get(), next_client.get()),
      base::OnceClosure());
  InstallFirstClient(keydown_switching_client.get());
  input_method_auralinux_->OnCommit(u"a");
  test_result_->ExpectAction("keydown:65");
  test_result_->Verify();
  RemoveLastClient(next_client.get());

  auto switching_client = std::make_unique<CallbackClient>(
      base::OnceClosure(),
      base::BindOnce(
          [](InputMethodAuraLinux* im, TextInputClientForTesting* next) {
            im->SetFocusedTextInputClient(next);
          },
          input_method_auralinux_.get(), next_client.get()));
  InstallFirstClient(switching_client.get());
  input_method_auralinux_->OnCommit(u"a");
  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();
  RemoveLastClient(next_client.get());

  auto local_im = std::make_unique<InputMethodAuraLinux>(
      delegate_.get(), gfx::kNullAcceleratedWidget);
  local_im->OnFocus();
  static_cast<LinuxInputMethodContextForTesting*>(
      local_im->GetContextForTesting())
      ->SetUsesKeylessCommits(true);
  auto destroying_client = std::make_unique<CallbackClient>(
      base::OnceClosure(),
      base::BindOnce(
          [](std::unique_ptr<InputMethodAuraLinux>* im) { im->reset(); },
          &local_im));
  local_im->SetFocusedTextInputClient(destroying_client.get());
  local_im->OnTextInputTypeChanged(destroying_client.get());
  local_im->OnCommit(u"a");
  test_result_->ExpectAction("keydown:65");
  test_result_->ExpectAction("keypress:97");
  test_result_->Verify();
  context_->DropClients();
}

// A commit without a preceding key event is dropped when the focused client
// does not accept text, and no key events are synthesized for it.
TEST_F(InputMethodAuraLinuxTest, AsyncCommitWithoutKeyEventTypeNone) {
  context_->SetSyncMode(false);
  context_->SetUsesKeylessCommits(true);

  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_NONE);
  InstallFirstClient(client.get());

  input_method_auralinux_->OnCommit(u"a");

  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, OnSetVirtualKeyboardOccludedBounds) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  input_method_auralinux_->SetFocusedTextInputClient(client.get());

  constexpr gfx::Rect kBounds(10, 20, 300, 400);
  input_method_auralinux_->OnSetVirtualKeyboardOccludedBounds(kBounds);

  EXPECT_EQ(client->caret_not_in_rect, kBounds);
  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, OnConfirmCompositionText) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  input_method_auralinux_->OnPreeditStart();
  CompositionText comp;
  comp.text = u"a";
  input_method_auralinux_->OnPreeditChanged(comp);

  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:a");
  test_result_->Verify();

  input_method_auralinux_->OnConfirmCompositionText(/*keep_selection=*/true);

  test_result_->ExpectAction("compositionend");
  test_result_->ExpectAction("textinput:a");

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, OnInsertImage) {
  const GURL some_image_url = GURL("");
  auto client = std::make_unique<TextInputClientForTesting>(
      TEXT_INPUT_TYPE_CONTENT_EDITABLE);
  InstallFirstClient(client.get());

  input_method_auralinux_->OnInsertImage(some_image_url);

  test_result_->ExpectAction("insertimage");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

TEST_F(InputMethodAuraLinuxTest, GetVirtualKeyboardController) {
  EXPECT_EQ(input_method_auralinux_->GetVirtualKeyboardController(),
            context_->GetVirtualKeyboardController());
}

TEST_F(InputMethodAuraLinuxTest, SetContentTypeWithUpdateFocus) {
  auto client1 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  auto client2 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_URL);

  EXPECT_EQ(context_->old_client(), nullptr);
  EXPECT_EQ(context_->new_client(), nullptr);

  input_method_auralinux_->SetFocusedTextInputClient(client1.get());

  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(context_->old_client(), nullptr);
  EXPECT_EQ(context_->new_client(), client1.get());

  input_method_auralinux_->SetFocusedTextInputClient(client2.get());

  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_URL);
  EXPECT_EQ(context_->old_client(), client1.get());
  EXPECT_EQ(context_->new_client(), client2.get());

  input_method_auralinux_->SetFocusedTextInputClient(client1.get());

  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(context_->old_client(), client2.get());
  EXPECT_EQ(context_->new_client(), client1.get());

  input_method_auralinux_->SetFocusedTextInputClient(nullptr);

  EXPECT_EQ(context_->input_type(), TEXT_INPUT_TYPE_NONE);
  EXPECT_EQ(context_->old_client(), client1.get());
  EXPECT_EQ(context_->new_client(), nullptr);

  RemoveLastClient(client1.get());
}

TEST_F(InputMethodAuraLinuxTest, CanComposeInline) {
  auto client1 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  auto client2 =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);

  client1->can_compose_inline = false;
  client2->can_compose_inline = true;

  input_method_auralinux_->SetFocusedTextInputClient(client1.get());
  EXPECT_EQ(context_->can_compose_inline(), false);

  input_method_auralinux_->SetFocusedTextInputClient(client2.get());
  EXPECT_EQ(context_->can_compose_inline(), true);
}

// An empty preedit (e.g. sent by ibus-pinyin after a reset) must not touch
// the client: SetCompositionText("") would delete a selection.
// See crbug.com/41497338.
TEST_F(InputMethodAuraLinuxTest, EmptyPreeditDoesNotDeleteSelection) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->selection_range = gfx::Range(2, 5);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:2");
  test_result_->ExpectAction("selectionrangeend:5");
  test_result_->Verify();

  input_method_auralinux_->OnPreeditChanged(CompositionText());
  test_result_->Verify();

  RemoveLastClient(client.get());
}

// A non-empty preedit while text is selected must still call
// SetCompositionText() so the client replaces the selection.
TEST_F(InputMethodAuraLinuxTest, NonEmptyPreeditReplacesSelection) {
  auto client =
      std::make_unique<TextInputClientForTesting>(TEXT_INPUT_TYPE_TEXT);
  InstallFirstClient(client.get());

  client->surrounding_text = u"abcdef";
  client->text_range = gfx::Range(0, 6);
  client->selection_range = gfx::Range(2, 5);
  input_method_auralinux_->OnCaretBoundsChanged(client.get());
  test_result_->ExpectAction("surroundingtext:abcdef");
  test_result_->ExpectAction("textrangestart:0");
  test_result_->ExpectAction("textrangeend:6");
  test_result_->ExpectAction("compositionrangestart:0");
  test_result_->ExpectAction("compositionrangeend:0");
  test_result_->ExpectAction("selectionrangestart:2");
  test_result_->ExpectAction("selectionrangeend:5");
  test_result_->Verify();

  CompositionText composition;
  composition.text = u"x";
  input_method_auralinux_->OnPreeditChanged(composition);
  test_result_->ExpectAction("compositionstart");
  test_result_->ExpectAction("compositionupdate:x");
  test_result_->Verify();

  RemoveLastClient(client.get());
}

}  // namespace
}  // namespace ui
