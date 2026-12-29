// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/ime/ash/input_method_ash.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <new>
#include <optional>
#include <queue>
#include <string>

#include "ash/constants/ash_features.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/char_iterator.h"
#include "base/memory/raw_ptr.h"
#include "base/notimplemented.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/ime_assistive_window_handler_interface.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/mock_ime_candidate_window_handler.h"
#include "ui/base/ime/ash/mock_ime_engine_handler.h"
#include "ui/base/ime/ash/mock_input_method_manager.h"
#include "ui/base/ime/ash/scoped_input_method_manager_for_testing.h"
#include "ui/base/ime/ash/text_input_method.h"
#include "ui/base/ime/ash/text_input_target.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/dummy_text_input_client.h"
#include "ui/base/ime/events.h"
#include "ui/base/ime/fake_text_input_client.h"
#include "ui/base/ime/ime_key_event_dispatcher.h"
#include "ui/base/ime/input_method_observer.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/ozone/events_ozone.h"
#include "ui/events/test/keyboard_layout.h"
#include "ui/gfx/geometry/rect.h"

namespace ash {

namespace {

using ::base::UTF16ToUTF8;
using ::ui::CompositionText;
using ::ui::FakeTextInputClient;
using ::ui::TextInputClient;

constexpr char16_t kSampleText[] = u"あいうえお";

using KeyEventCallback = TextInputMethod::KeyEventDoneCallback;

uint32_t GetOffsetInUTF16(const std::u16string& utf16_string,
                          uint32_t utf8_offset) {
  DCHECK_LT(utf8_offset, utf16_string.size());
  base::i18n::UTF16CharIterator char_iterator(utf16_string);
  for (size_t i = 0; i < utf8_offset; ++i) {
    char_iterator.Advance();
  }
  return char_iterator.array_pos();
}

class SelfDeletingTextInputClient : public ui::DummyTextInputClient {
 public:
  explicit SelfDeletingTextInputClient(InputMethodAsh* input_method)
      : ui::DummyTextInputClient(ui::TEXT_INPUT_TYPE_TEXT),
        input_method_(input_method) {}

  void SetCompositionText(const CompositionText& composition) override {
    input_method_->DetachTextInputClient(this);
    delete this;
  }

 private:
  raw_ptr<InputMethodAsh> input_method_;
};

}  // namespace

class TestableInputMethodAsh : public InputMethodAsh {
 public:
  explicit TestableInputMethodAsh(
      ui::ImeKeyEventDispatcher* ime_key_event_dispatcher)
      : InputMethodAsh(ime_key_event_dispatcher),
        process_key_event_post_ime_call_count_(0) {}

  struct ProcessKeyEventPostIMEArgs {
    ProcessKeyEventPostIMEArgs()
        : event(ui::EventType::kUnknown,
                ui::VKEY_UNKNOWN,
                ui::DomCode::NONE,
                ui::EF_NONE),
          handled_state(ui::ime::KeyEventHandledState::kNotHandled) {}
    ui::KeyEvent event;
    ui::ime::KeyEventHandledState handled_state;
  };

  // Overridden from InputMethodAsh:
  ui::EventDispatchDetails ProcessKeyEventPostIME(
      ui::KeyEvent* key_event,
      ui::ime::KeyEventHandledState handled_state,
      bool stopped_propagation) override {
    ui::EventDispatchDetails details = InputMethodAsh::ProcessKeyEventPostIME(
        key_event, handled_state, stopped_propagation);
    process_key_event_post_ime_args_.event = *key_event;
    process_key_event_post_ime_args_.handled_state = handled_state;
    ++process_key_event_post_ime_call_count_;
    return details;
  }
  void CommitText(
      const std::u16string& text,
      TextInputClient::InsertTextCursorBehavior cursor_behavior) override {
    InputMethodAsh::CommitText(text, cursor_behavior);
    text_committed_ = text;
  }

  void SetEditableSelectionRange(gfx::Range range) {
    GetTextInputClient()->SetEditableSelectionRange(range);
  }

  void ResetCallCount() { process_key_event_post_ime_call_count_ = 0; }

  const ProcessKeyEventPostIMEArgs& process_key_event_post_ime_args() const {
    return process_key_event_post_ime_args_;
  }

  int process_key_event_post_ime_call_count() const {
    return process_key_event_post_ime_call_count_;
  }

  const std::u16string& text_committed() const { return text_committed_; }

  // Change access rights for testing.
  using InputMethodAsh::ExtractCompositionText;
  using InputMethodAsh::HasInputMethodResult;
  using InputMethodAsh::ResetContext;

 private:
  ProcessKeyEventPostIMEArgs process_key_event_post_ime_args_;
  int process_key_event_post_ime_call_count_;
  std::u16string text_committed_;
};

class SetSurroundingTextVerifier {
 public:
  SetSurroundingTextVerifier(const std::string& expected_surrounding_text,
                             uint32_t expected_cursor_position,
                             uint32_t expected_anchor_position)
      : expected_surrounding_text_(expected_surrounding_text),
        expected_cursor_position_(expected_cursor_position),
        expected_anchor_position_(expected_anchor_position) {}

  SetSurroundingTextVerifier(const SetSurroundingTextVerifier&) = delete;
  SetSurroundingTextVerifier& operator=(const SetSurroundingTextVerifier&) =
      delete;

  void Verify(const std::string& text,
              uint32_t cursor_pos,
              uint32_t anchor_pos) {
    EXPECT_EQ(expected_surrounding_text_, text);
    EXPECT_EQ(expected_cursor_position_, cursor_pos);
    EXPECT_EQ(expected_anchor_position_, anchor_pos);
  }

 private:
  const std::string expected_surrounding_text_;
  const uint32_t expected_cursor_position_;
  const uint32_t expected_anchor_position_;
};

class TestInputMethodManager : public input_method::MockInputMethodManager {
  class TestState : public MockInputMethodManager::State {
   public:
    TestState() { Reset(); }

    TestState(const TestState&) = delete;
    TestState& operator=(const TestState&) = delete;

    // InputMethodManager::State:
    void ChangeInputMethodToJpKeyboard() override {
      is_jp_kbd_ = true;
      is_jp_ime_ = false;
    }
    void ChangeInputMethodToJpIme() override {
      is_jp_kbd_ = false;
      is_jp_ime_ = true;
    }
    void ToggleInputMethodForJpIme() override {
      if (!is_jp_ime_) {
        is_jp_kbd_ = false;
        is_jp_ime_ = true;
      } else {
        is_jp_kbd_ = true;
        is_jp_ime_ = false;
      }
    }
    void Reset() {
      is_jp_kbd_ = false;
      is_jp_ime_ = false;
    }
    bool is_jp_kbd() const { return is_jp_kbd_; }
    bool is_jp_ime() const { return is_jp_ime_; }

   protected:
    ~TestState() override = default;

   private:
    bool is_jp_kbd_ = false;
    bool is_jp_ime_ = false;
  };

 private:
  scoped_refptr<TestState> state_;

 public:
  TestInputMethodManager() {
    state_ = scoped_refptr<TestState>(new TestState());
  }

  TestInputMethodManager(const TestInputMethodManager&) = delete;
  TestInputMethodManager& operator=(const TestInputMethodManager&) = delete;

  TestState* state() { return state_.get(); }

  scoped_refptr<InputMethodManager::State> GetActiveIMEState() override {
    return scoped_refptr<InputMethodManager::State>(state_.get());
  }
};

class NiceMockIMEEngine : public MockIMEEngineHandler {
 public:
  MOCK_METHOD1(Focus, void(const InputContext&));
  MOCK_METHOD0(Blur, void());
  MOCK_METHOD1(SetCaretBounds, void(const gfx::Rect&));
  MOCK_METHOD3(SetSurroundingText,
               void(const std::u16string&, gfx::Range, uint32_t));
};

class MockInputMethodObserver : public ui::InputMethodObserver {
 public:
  MOCK_METHOD(void, OnFocus, (), (override));
  MOCK_METHOD(void, OnBlur, (), (override));
  MOCK_METHOD(void,
              OnCaretBoundsChanged,
              (const ui::TextInputClient*),
              (override));
  MOCK_METHOD(void,
              OnTextInputStateChanged,
              (const ui::TextInputClient*),
              (override));
  MOCK_METHOD(void,
              OnInputMethodDestroyed,
              (const ui::InputMethod*),
              (override));
};

class MockCandidateWindowHandler : public MockIMECandidateWindowHandler {
 public:
  MOCK_METHOD(void,
              SetCursorAndCompositionBounds,
              (const gfx::Rect&, const gfx::Rect&),
              (override));
};

class MockAssistiveWindowHandler : public IMEAssistiveWindowHandlerInterface {
 public:
  std::u16string GetSuggestionText() const override { return {}; }
  size_t GetConfirmedLength() const override { return 0; }
  void Announce(const std::u16string& message) override {}
  MOCK_METHOD(void, SetBounds, (const Bounds&), (override));
};

class InputMethodAshTest : public ui::ImeKeyEventDispatcher,
                           public testing::Test,
                           public ui::DummyTextInputClient {
 public:
  InputMethodAshTest()
      : dispatched_key_event_(ui::EventType::kUnknown,
                              ui::VKEY_UNKNOWN,
                              ui::EF_NONE),
        stop_propagation_post_ime_(false) {
    ResetFlags();
  }

  InputMethodAshTest(const InputMethodAshTest&) = delete;
  InputMethodAshTest& operator=(const InputMethodAshTest&) = delete;

  ~InputMethodAshTest() override = default;

  void SetUp() override {
    mock_ime_engine_handler_ = std::make_unique<MockIMEEngineHandler>();
    IMEBridge::Get()->SetCurrentEngineHandler(mock_ime_engine_handler_.get());

    mock_ime_candidate_window_handler_ =
        std::make_unique<MockIMECandidateWindowHandler>();
    IMEBridge::Get()->SetCandidateWindowHandler(
        mock_ime_candidate_window_handler_.get());

    input_method_ash_ = std::make_unique<TestableInputMethodAsh>(this);
    input_method_ash_->SetFocusedTextInputClient(this);

    input_method_manager_.emplace();
  }

  void TearDown() override {
    if (input_method_ash_.get()) {
      input_method_ash_->SetFocusedTextInputClient(nullptr);
    }
    input_method_ash_.reset();
    IMEBridge::Get()->SetCurrentEngineHandler(nullptr);
    IMEBridge::Get()->SetCandidateWindowHandler(nullptr);
    mock_ime_engine_handler_.reset();
    mock_ime_candidate_window_handler_.reset();
    input_method_manager_.reset();

    ResetFlags();
  }

  // Overridden from ui::ImeKeyEventDispatcher:
  ui::EventDispatchDetails DispatchKeyEventPostIME(
      ui::KeyEvent* event) override {
    dispatched_key_event_ = *event;
    if (on_dispatch_key_event_post_ime_) {
      std::move(on_dispatch_key_event_post_ime_).Run();
    }
    if (stop_propagation_post_ime_) {
      event->StopPropagation();
    }
    return ui::EventDispatchDetails();
  }

  // Overridden from ui::TextInputClient:
  void SetCompositionText(const CompositionText& composition) override {
    composition_text_ = composition;
  }
  size_t ConfirmCompositionText(bool keep_selection) override {
    // TODO(b/134473433) Modify this function so that the selection is not
    // changed when text committed
    NOTIMPLEMENTED_LOG_ONCE();
    confirmed_text_ = composition_text_;
    composition_text_ = CompositionText();
    return confirmed_text_.text.length();
  }
  void ClearCompositionText() override {
    composition_text_ = CompositionText();
  }
  void InsertText(
      const std::u16string& text,
      TextInputClient::InsertTextCursorBehavior cursor_behavior) override {
    inserted_text_ = text;
  }
  void InsertChar(const ui::KeyEvent& event) override {
    inserted_char_ = event.GetCharacter();
    inserted_char_flags_ = event.flags();
  }
  ui::TextInputType GetTextInputType() const override { return input_type_; }
  ui::TextInputMode GetTextInputMode() const override { return input_mode_; }
  bool CanComposeInline() const override { return can_compose_inline_; }
  gfx::Rect GetCaretBounds() const override { return caret_bounds_; }
  bool HasCompositionText() const override {
    return composition_text_ != CompositionText();
  }
  bool GetTextRange(gfx::Range* range) const override {
    *range = text_range_;
    return true;
  }
  bool GetEditableSelectionRange(gfx::Range* range) const override {
    *range = selection_range_;
    return true;
  }
  bool GetTextFromRange(const gfx::Range& range,
                        std::u16string* text) const override {
    *text = surrounding_text_.substr(range.GetMin(), range.length());
    return true;
  }
  void OnInputMethodChanged() override {
    ++on_input_method_changed_call_count_;
  }
  bool SetCompositionFromExistingText(
      const gfx::Range& range,
      const std::vector<ui::ImeTextSpan>& ui_ime_text_spans) override {
    composition_text_ = CompositionText();
    GetTextFromRange(range, &composition_text_.text);
    return true;
  }
  bool SetAutocorrectRange(const gfx::Range& range) override {
    // TODO(crbug.com/1277388): This is a workaround to ensure that the range is
    // valid in the text. Change to use FakeTextInputClient instead of
    // `ui::DummyTextInputClient` so that the text contents can be queried
    // accurately.
    if (!inserted_text_.empty() || inserted_char_ != 0) {
      return ui::DummyTextInputClient::SetAutocorrectRange(range);
    }
    return range.is_empty();
  }

  bool HasNativeEvent() const { return dispatched_key_event_.HasNativeEvent(); }

  void ResetFlags() {
    dispatched_key_event_ =
        ui::KeyEvent(ui::EventType::kUnknown, ui::VKEY_UNKNOWN, ui::EF_NONE);

    composition_text_ = CompositionText();
    confirmed_text_ = CompositionText();
    inserted_text_.clear();
    inserted_char_ = 0;
    inserted_char_flags_ = 0;
    on_input_method_changed_call_count_ = 0;

    input_type_ = ui::TEXT_INPUT_TYPE_NONE;
    input_mode_ = ui::TEXT_INPUT_MODE_DEFAULT;
    can_compose_inline_ = true;
    caret_bounds_ = gfx::Rect();

    set_autocorrect_enabled(true);
  }

 protected:
  std::unique_ptr<TestableInputMethodAsh> input_method_ash_;

  // Copy of the dispatched key event.
  ui::KeyEvent dispatched_key_event_;

  // Variables for remembering the parameters that are passed to
  // ui::TextInputClient functions.
  CompositionText composition_text_;
  CompositionText confirmed_text_;
  std::u16string inserted_text_;
  char16_t inserted_char_;
  unsigned int on_input_method_changed_call_count_;
  int inserted_char_flags_;

  // Variables that will be returned from the ui::TextInputClient functions.
  ui::TextInputType input_type_;
  ui::TextInputMode input_mode_;
  bool can_compose_inline_;
  gfx::Rect caret_bounds_;
  gfx::Range text_range_;
  gfx::Range selection_range_;
  std::u16string surrounding_text_;

  std::unique_ptr<MockIMEEngineHandler> mock_ime_engine_handler_;
  std::unique_ptr<MockIMECandidateWindowHandler>
      mock_ime_candidate_window_handler_;

  bool stop_propagation_post_ime_;

  // If set, run synchronously from within DispatchKeyEventPostIME() to
  // simulate event handling that runs while a key event is being dispatched
  // and that may change or destroy the focused text input client.
  base::OnceClosure on_dispatch_key_event_post_ime_;

  std::optional<
      input_method::ScopedInputMethodManagerForTesting<TestInputMethodManager>>
      input_method_manager_;

  base::test::TaskEnvironment task_environment_;
};

// Tests public APIs in `ui::InputMethod` first.

TEST_F(InputMethodAshTest, GetInputTextType) {
  InputMethodAsh ime(this);
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  EXPECT_EQ(ime.GetTextInputType(), ui::TEXT_INPUT_TYPE_TEXT);

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest, OnTextInputTypeChangedChangesInputType) {
  InputMethodAsh ime(this);
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  ime.SetFocusedTextInputClient(&fake_text_input_client);
  fake_text_input_client.set_text_input_type(ui::TEXT_INPUT_TYPE_PASSWORD);

  ime.OnTextInputTypeChanged(&fake_text_input_client);

  EXPECT_EQ(ime.GetTextInputType(), ui::TEXT_INPUT_TYPE_PASSWORD);

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest, HasBeenPasswordShouldTriggerPassword) {
  InputMethodAsh ime(this);
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetFlags(ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);

  ime.SetFocusedTextInputClient(&fake_text_input_client);

  EXPECT_EQ(mock_ime_engine_handler_->last_text_input_context().type,
            ui::TEXT_INPUT_TYPE_PASSWORD);

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest, HasBeenCustomPasswordShouldTriggerPassword) {
  InputMethodAsh ime(this);
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetFlags(ui::TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD);

  ime.SetFocusedTextInputClient(&fake_text_input_client);

  EXPECT_EQ(mock_ime_engine_handler_->last_text_input_context().type,
            ui::TEXT_INPUT_TYPE_PASSWORD);

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest, GetTextInputClient) {
  EXPECT_EQ(this, input_method_ash_->GetTextInputClient());
  input_method_ash_->SetFocusedTextInputClient(nullptr);
  EXPECT_EQ(nullptr, input_method_ash_->GetTextInputClient());
}

TEST_F(InputMethodAshTest, GetInputTextType_WithoutFocusedClient) {
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_NONE, input_method_ash_->GetTextInputType());
  input_method_ash_->SetFocusedTextInputClient(nullptr);
  input_type_ = ui::TEXT_INPUT_TYPE_PASSWORD;
  input_method_ash_->OnTextInputTypeChanged(this);
  // The OnTextInputTypeChanged() call above should be ignored since |this| is
  // not the current focused client.
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_NONE, input_method_ash_->GetTextInputType());

  input_method_ash_->SetFocusedTextInputClient(this);
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_PASSWORD,
            input_method_ash_->GetTextInputType());
}

TEST_F(InputMethodAshTest, OnWillChangeFocusedClientClearAutocorrectRange) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->SetFocusedTextInputClient(this);
  input_method_ash_->CommitText(
      u"hello",
      TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  input_method_ash_->SetAutocorrectRange(gfx::Range(0, 5), base::DoNothing());
  EXPECT_EQ(gfx::Range(0, 5), this->GetAutocorrectRange());

  input_method_ash_->SetFocusedTextInputClient(nullptr);
  EXPECT_EQ(gfx::Range(), this->GetAutocorrectRange());
}

// Confirm that IBusClient::Focus is called on "connected" if input_type_ is
// TEXT.
TEST_F(InputMethodAshTest, Focus_Text) {
  // A context shouldn't be created since the daemon is not running.
  EXPECT_EQ(0U, on_input_method_changed_call_count_);
  // Click a text input form.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  // Since a form has focus, IBusClient::Focus() should be called.
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(1, mock_ime_candidate_window_handler_
                   ->set_cursor_and_composition_bounds_call_count());
  // ui::TextInputClient::OnInputMethodChanged() should be called when
  // `InputMethodAsh` connects/disconnects to/from ibus-daemon and the
  // current text input type is not NONE.
  EXPECT_EQ(1U, on_input_method_changed_call_count_);
}

// Confirm that InputMethodEngine::Focus is called on "connected" even if
// input_type_ is PASSWORD.
TEST_F(InputMethodAshTest, Focus_Password) {
  EXPECT_EQ(0U, on_input_method_changed_call_count_);
  input_type_ = ui::TEXT_INPUT_TYPE_PASSWORD;
  input_method_ash_->OnTextInputTypeChanged(this);
  // InputMethodEngine::Focus() should be called even for password field.
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(1U, on_input_method_changed_call_count_);
}

// Confirm that IBusClient::Blur is called as expected.
TEST_F(InputMethodAshTest, Blur_None) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(0, mock_ime_engine_handler_->focus_out_call_count());
  input_type_ = ui::TEXT_INPUT_TYPE_NONE;
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_out_call_count());
}

// Confirm that IBusClient::Blur is called as expected.
TEST_F(InputMethodAshTest, Blur_Password) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(0, mock_ime_engine_handler_->focus_out_call_count());
  input_type_ = ui::TEXT_INPUT_TYPE_PASSWORD;
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(2, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_out_call_count());
}

// Focus/Blur scenario test
TEST_F(InputMethodAshTest, Focus_Scenario) {
  // Confirm that both Focus and Blur are NOT called.
  EXPECT_EQ(0, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(0, mock_ime_engine_handler_->focus_out_call_count());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_NONE,
            mock_ime_engine_handler_->last_text_input_context().type);
  EXPECT_EQ(ui::TEXT_INPUT_MODE_DEFAULT,
            mock_ime_engine_handler_->last_text_input_context().mode);

  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_mode_ = ui::TEXT_INPUT_MODE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  // Confirm that only Focus is called, the TextInputType is TEXT and the
  // TextInputMode is LATIN..
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(0, mock_ime_engine_handler_->focus_out_call_count());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_TEXT,
            mock_ime_engine_handler_->last_text_input_context().type);
  EXPECT_EQ(ui::TEXT_INPUT_MODE_TEXT,
            mock_ime_engine_handler_->last_text_input_context().mode);

  input_mode_ = ui::TEXT_INPUT_MODE_SEARCH;
  input_method_ash_->OnTextInputTypeChanged(this);
  // Confirm that both Focus and Blur are called for mode change.
  EXPECT_EQ(2, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(1, mock_ime_engine_handler_->focus_out_call_count());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_TEXT,
            mock_ime_engine_handler_->last_text_input_context().type);
  EXPECT_EQ(ui::TEXT_INPUT_MODE_SEARCH,
            mock_ime_engine_handler_->last_text_input_context().mode);

  input_type_ = ui::TEXT_INPUT_TYPE_URL;
  input_method_ash_->OnTextInputTypeChanged(this);
  // Confirm that both Focus and Blur are called and the TextInputType is
  // changed to URL.
  EXPECT_EQ(3, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(2, mock_ime_engine_handler_->focus_out_call_count());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_URL,
            mock_ime_engine_handler_->last_text_input_context().type);
  EXPECT_EQ(ui::TEXT_INPUT_MODE_SEARCH,
            mock_ime_engine_handler_->last_text_input_context().mode);

  // Confirm that Blur is called when set focus to NULL client.
  input_method_ash_->SetFocusedTextInputClient(nullptr);
  EXPECT_EQ(3, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(3, mock_ime_engine_handler_->focus_out_call_count());
  // Confirm that Focus is called when set focus to this client.
  input_method_ash_->SetFocusedTextInputClient(this);
  EXPECT_EQ(4, mock_ime_engine_handler_->focus_in_call_count());
  EXPECT_EQ(3, mock_ime_engine_handler_->focus_out_call_count());
}

// Test if the new |caret_bounds_| is correctly sent to ibus-daemon.
TEST_F(InputMethodAshTest, OnCaretBoundsChanged) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  EXPECT_EQ(1, mock_ime_candidate_window_handler_
                   ->set_cursor_and_composition_bounds_call_count());
  caret_bounds_ = gfx::Rect(1, 2, 3, 4);
  input_method_ash_->OnCaretBoundsChanged(this);
  EXPECT_EQ(2, mock_ime_candidate_window_handler_
                   ->set_cursor_and_composition_bounds_call_count());
  caret_bounds_ = gfx::Rect(0, 2, 3, 4);
  input_method_ash_->OnCaretBoundsChanged(this);
  EXPECT_EQ(3, mock_ime_candidate_window_handler_
                   ->set_cursor_and_composition_bounds_call_count());
  caret_bounds_ = gfx::Rect(0, 2, 3, 4);  // unchanged
  input_method_ash_->OnCaretBoundsChanged(this);
  // Current InputMethodAsh implementation performs the IPC
  // regardless of the bounds are changed or not.
  EXPECT_EQ(4, mock_ime_candidate_window_handler_
                   ->set_cursor_and_composition_bounds_call_count());
}

TEST_F(InputMethodAshTest, OnCaretBoundsChanged_ClientDestroyedInObserver) {
  TextInputClient* prev_client = input_method_ash_->GetTextInputClient();
  auto client =
      std::make_unique<ui::DummyTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  ui::DummyTextInputClient next_client(ui::TEXT_INPUT_TYPE_TEXT);
  input_method_ash_->SetFocusedTextInputClient(client.get());

  ::testing::NiceMock<MockInputMethodObserver> observer;
  EXPECT_CALL(observer, OnCaretBoundsChanged(client.get())).WillOnce([&] {
    input_method_ash_->SetFocusedTextInputClient(&next_client);
    client.reset();
  });
  EXPECT_CALL(observer, OnCaretBoundsChanged(&next_client));
  input_method_ash_->AddObserver(&observer);

  input_method_ash_->OnCaretBoundsChanged(client.get());

  EXPECT_EQ(&next_client, input_method_ash_->GetTextInputClient());
  input_method_ash_->RemoveObserver(&observer);
  input_method_ash_->SetFocusedTextInputClient(prev_client);
}

TEST_F(InputMethodAshTest, OnCaretBoundsChanged_ClientDestroyedInEngine) {
  TextInputClient* prev_client = input_method_ash_->GetTextInputClient();
  auto client =
      std::make_unique<ui::DummyTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  input_method_ash_->SetFocusedTextInputClient(client.get());

  ::testing::NiceMock<NiceMockIMEEngine> mock_engine;
  EXPECT_CALL(mock_engine, SetCaretBounds).WillOnce([&] {
    input_method_ash_->DetachTextInputClient(client.get());
    client.reset();
  });
  TextInputMethod* prev_engine = IMEBridge::Get()->GetCurrentEngineHandler();
  IMEBridge::Get()->SetCurrentEngineHandler(&mock_engine);

  input_method_ash_->OnCaretBoundsChanged(client.get());

  EXPECT_EQ(nullptr, input_method_ash_->GetTextInputClient());
  IMEBridge::Get()->SetCurrentEngineHandler(prev_engine);
  input_method_ash_->SetFocusedTextInputClient(prev_client);
}

TEST_F(InputMethodAshTest,
       OnCaretBoundsChanged_ClientDestroyedInCandidateWindow) {
  TextInputClient* prev_client = input_method_ash_->GetTextInputClient();
  auto client =
      std::make_unique<ui::DummyTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  input_method_ash_->SetFocusedTextInputClient(client.get());

  ::testing::NiceMock<MockCandidateWindowHandler> mock_candidate_window;
  EXPECT_CALL(mock_candidate_window, SetCursorAndCompositionBounds)
      .WillOnce([&] {
        input_method_ash_->DetachTextInputClient(client.get());
        client.reset();
      });
  IMECandidateWindowHandlerInterface* prev_handler =
      IMEBridge::Get()->GetCandidateWindowHandler();
  IMEBridge::Get()->SetCandidateWindowHandler(&mock_candidate_window);

  input_method_ash_->OnCaretBoundsChanged(client.get());

  EXPECT_EQ(nullptr, input_method_ash_->GetTextInputClient());
  IMEBridge::Get()->SetCandidateWindowHandler(prev_handler);
  input_method_ash_->SetFocusedTextInputClient(prev_client);
}

TEST_F(InputMethodAshTest,
       OnCaretBoundsChanged_ClientDestroyedInAssistiveWindow) {
  TextInputClient* prev_client = input_method_ash_->GetTextInputClient();
  auto client =
      std::make_unique<ui::DummyTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  input_method_ash_->SetFocusedTextInputClient(client.get());

  ::testing::NiceMock<MockAssistiveWindowHandler> mock_assistive_window;
  EXPECT_CALL(mock_assistive_window, SetBounds).WillOnce([&] {
    input_method_ash_->DetachTextInputClient(client.get());
    client.reset();
  });
  IMEAssistiveWindowHandlerInterface* prev_handler =
      IMEBridge::Get()->GetAssistiveWindowHandler();
  IMEBridge::Get()->SetAssistiveWindowHandler(&mock_assistive_window);

  input_method_ash_->OnCaretBoundsChanged(client.get());

  EXPECT_EQ(nullptr, input_method_ash_->GetTextInputClient());
  IMEBridge::Get()->SetAssistiveWindowHandler(prev_handler);
  input_method_ash_->SetFocusedTextInputClient(prev_client);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_NoAttribute) {
  const std::u16string kSampleAsciiText = u"Sample Text";
  const uint32_t kCursorPos = 2UL;

  CompositionText ash_composition_text;
  ash_composition_text.text = kSampleAsciiText;

  CompositionText composition_text = input_method_ash_->ExtractCompositionText(
      ash_composition_text, kCursorPos);
  EXPECT_EQ(kSampleAsciiText, composition_text.text);
  // If there is no selection, |selection| represents cursor position.
  EXPECT_EQ(kCursorPos, composition_text.selection.start());
  EXPECT_EQ(kCursorPos, composition_text.selection.end());
  // If there is no underline, |ime_text_spans| contains one underline and it is
  // whole text underline.
  ASSERT_EQ(1UL, composition_text.ime_text_spans.size());
  EXPECT_EQ(0UL, composition_text.ime_text_spans[0].start_offset);
  EXPECT_EQ(kSampleAsciiText.size(),
            composition_text.ime_text_spans[0].end_offset);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThin,
            composition_text.ime_text_spans[0].thickness);
}

TEST_F(InputMethodAshTest, SetCompositionTextFails) {
  InputMethodAsh ime(this);
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  EXPECT_EQ(ime.GetTextInputType(), ui::TEXT_INPUT_TYPE_TEXT);
  // Intentionally have a range start that does not exist.
  EXPECT_FALSE(ime.SetCompositionRange(10000, 5, {}));

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_SingleUnderline) {
  const uint32_t kCursorPos = 2UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  ui::ImeTextSpan underline(ui::ImeTextSpan::Type::kComposition, 1UL, 4UL,
                            ui::ImeTextSpan::Thickness::kThin,
                            ui::ImeTextSpan::UnderlineStyle::kSolid,
                            SK_ColorTRANSPARENT);
  composition_text.ime_text_spans.push_back(underline);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  // If there is no selection, |selection| represents cursor position.
  EXPECT_EQ(kCursorPos, composition_text2.selection.start());
  EXPECT_EQ(kCursorPos, composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.start_offset),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.end_offset),
            composition_text2.ime_text_spans[0].end_offset);
  // Single underline represents as thin line with text color.
  EXPECT_EQ(SK_ColorTRANSPARENT,
            composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThin,
            composition_text2.ime_text_spans[0].thickness);
  EXPECT_EQ(static_cast<SkColor>(SK_ColorTRANSPARENT),
            composition_text2.ime_text_spans[0].background_color);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_DoubleUnderline) {
  const uint32_t kCursorPos = 2UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  ui::ImeTextSpan underline(ui::ImeTextSpan::Type::kComposition, 1UL, 4UL,
                            ui::ImeTextSpan::Thickness::kThick,
                            ui::ImeTextSpan::UnderlineStyle::kSolid,
                            SK_ColorTRANSPARENT);
  composition_text.ime_text_spans.push_back(underline);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  // If there is no selection, |selection| represents cursor position.
  EXPECT_EQ(kCursorPos, composition_text2.selection.start());
  EXPECT_EQ(kCursorPos, composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.start_offset),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.end_offset),
            composition_text2.ime_text_spans[0].end_offset);
  // Double underline represents as thick line with text color.
  EXPECT_EQ(SK_ColorTRANSPARENT,
            composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThick,
            composition_text2.ime_text_spans[0].thickness);
  EXPECT_EQ(static_cast<SkColor>(SK_ColorTRANSPARENT),
            composition_text2.ime_text_spans[0].background_color);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_ErrorUnderline) {
  const uint32_t kCursorPos = 2UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  ui::ImeTextSpan underline(ui::ImeTextSpan::Type::kComposition, 1UL, 4UL,
                            ui::ImeTextSpan::Thickness::kThin,
                            ui::ImeTextSpan::UnderlineStyle::kSolid,
                            SK_ColorTRANSPARENT);
  underline.underline_color = SK_ColorRED;
  composition_text.ime_text_spans.push_back(underline);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  EXPECT_EQ(kCursorPos, composition_text2.selection.start());
  EXPECT_EQ(kCursorPos, composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.start_offset),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, underline.end_offset),
            composition_text2.ime_text_spans[0].end_offset);
  // Error underline represents as red thin line.
  EXPECT_EQ(SK_ColorRED, composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThin,
            composition_text2.ime_text_spans[0].thickness);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_Selection) {
  const uint32_t kCursorPos = 2UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  composition_text.selection.set_start(1UL);
  composition_text.selection.set_end(4UL);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  EXPECT_EQ(kCursorPos, composition_text2.selection.start());
  EXPECT_EQ(kCursorPos, composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.start()),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.end()),
            composition_text2.ime_text_spans[0].end_offset);
  EXPECT_EQ(SK_ColorTRANSPARENT,
            composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThick,
            composition_text2.ime_text_spans[0].thickness);
  EXPECT_EQ(static_cast<SkColor>(SK_ColorTRANSPARENT),
            composition_text2.ime_text_spans[0].background_color);
}

TEST_F(InputMethodAshTest,
       ExtractCompositionTextTest_SelectionStartWithCursor) {
  const uint32_t kCursorPos = 1UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  composition_text.selection.set_start(kCursorPos);
  composition_text.selection.set_end(4UL);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  // If the cursor position is same as selection bounds, selection start
  // position become opposit side of selection from cursor.
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.end()),
            composition_text2.selection.start());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, kCursorPos),
            composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.start()),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.end()),
            composition_text2.ime_text_spans[0].end_offset);
  EXPECT_EQ(SK_ColorTRANSPARENT,
            composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThick,
            composition_text2.ime_text_spans[0].thickness);
  EXPECT_EQ(static_cast<SkColor>(SK_ColorTRANSPARENT),
            composition_text2.ime_text_spans[0].background_color);
}

TEST_F(InputMethodAshTest, ExtractCompositionTextTest_SelectionEndWithCursor) {
  const uint32_t kCursorPos = 4UL;

  // Set up Ash composition text with one underline attribute.
  CompositionText composition_text;
  composition_text.text = kSampleText;
  composition_text.selection.set_start(1UL);
  composition_text.selection.set_end(kCursorPos);

  CompositionText composition_text2 =
      input_method_ash_->ExtractCompositionText(composition_text, kCursorPos);
  EXPECT_EQ(kSampleText, composition_text2.text);
  // If the cursor position is same as selection bounds, selection start
  // position become opposit side of selection from cursor.
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.start()),
            composition_text2.selection.start());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, kCursorPos),
            composition_text2.selection.end());
  ASSERT_EQ(1UL, composition_text2.ime_text_spans.size());
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.start()),
            composition_text2.ime_text_spans[0].start_offset);
  EXPECT_EQ(GetOffsetInUTF16(kSampleText, composition_text.selection.end()),
            composition_text2.ime_text_spans[0].end_offset);
  EXPECT_EQ(SK_ColorTRANSPARENT,
            composition_text2.ime_text_spans[0].underline_color);
  EXPECT_EQ(ui::ImeTextSpan::Thickness::kThick,
            composition_text2.ime_text_spans[0].thickness);
  EXPECT_EQ(static_cast<SkColor>(SK_ColorTRANSPARENT),
            composition_text2.ime_text_spans[0].background_color);
}

TEST_F(InputMethodAshTest, SurroundingText_NoSelectionTest) {
  // Click a text input form.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Set the TextInputClient behaviors.
  surrounding_text_ = u"abcdef";
  text_range_ = gfx::Range(0, 6);
  selection_range_ = gfx::Range(3, 3);

  // Set the verifier for SetSurroundingText mock call.
  SetSurroundingTextVerifier verifier(UTF16ToUTF8(surrounding_text_), 3, 3);

  input_method_ash_->OnCaretBoundsChanged(this);

  // Check the call count.
  EXPECT_EQ(1, mock_ime_engine_handler_->set_surrounding_text_call_count());
  EXPECT_EQ(surrounding_text_,
            mock_ime_engine_handler_->last_set_surrounding_text());
  EXPECT_EQ(gfx::Range(3),
            mock_ime_engine_handler_->last_set_selection_range());
}

TEST_F(InputMethodAshTest, SurroundingText_SelectionTest) {
  // Click a text input form.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Set the TextInputClient behaviors.
  surrounding_text_ = u"abcdef";
  text_range_ = gfx::Range(0, 6);
  selection_range_ = gfx::Range(2, 5);

  // Set the verifier for SetSurroundingText mock call.
  SetSurroundingTextVerifier verifier(UTF16ToUTF8(surrounding_text_), 2, 5);

  input_method_ash_->OnCaretBoundsChanged(this);

  // Check the call count.
  EXPECT_EQ(1, mock_ime_engine_handler_->set_surrounding_text_call_count());
  EXPECT_EQ(surrounding_text_,
            mock_ime_engine_handler_->last_set_surrounding_text());
  EXPECT_EQ(gfx::Range(2, 5),
            mock_ime_engine_handler_->last_set_selection_range());
}

TEST_F(InputMethodAshTest, SurroundingText_PartialText) {
  // Click a text input form.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Set the TextInputClient behaviors.
  surrounding_text_ = u"abcdefghij";
  text_range_ = gfx::Range(5, 10);
  selection_range_ = gfx::Range(7, 9);

  input_method_ash_->OnCaretBoundsChanged(this);

  // Check the call count.
  EXPECT_EQ(1, mock_ime_engine_handler_->set_surrounding_text_call_count());
  // Set the verifier for SetSurroundingText mock call.
  // Here (2, 4) is selection range in expected surrounding text coordinates.
  EXPECT_EQ(u"fghij", mock_ime_engine_handler_->last_set_surrounding_text());
  EXPECT_EQ(gfx::Range(2, 4),
            mock_ime_engine_handler_->last_set_selection_range());
}

TEST_F(InputMethodAshTest, SurroundingText_BecomeEmptyText) {
  // Click a text input form.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Set the TextInputClient behaviors.
  // If the surrounding text becomes empty, text_range become (0, 0) and
  // selection range become invalid.
  surrounding_text_ = u"";
  text_range_ = gfx::Range(0, 0);
  selection_range_ = gfx::Range::InvalidRange();

  input_method_ash_->OnCaretBoundsChanged(this);

  // Check the call count.
  EXPECT_EQ(0, mock_ime_engine_handler_->set_surrounding_text_call_count());

  // Should not be called twice with same condition.
  input_method_ash_->OnCaretBoundsChanged(this);
  EXPECT_EQ(0, mock_ime_engine_handler_->set_surrounding_text_call_count());
}

TEST_F(InputMethodAshTest, SurroundingText_EventOrder) {
  ::testing::NiceMock<NiceMockIMEEngine> mock_engine;
  IMEBridge::Get()->SetCurrentEngineHandler(&mock_engine);

  {
    // Switches the text input client.
    ::testing::InSequence seq;
    EXPECT_CALL(mock_engine, Blur);
    EXPECT_CALL(mock_engine, Focus);
    EXPECT_CALL(mock_engine, SetSurroundingText);

    surrounding_text_ = u"a";
    text_range_ = gfx::Range(0, 1);
    selection_range_ = gfx::Range(0, 0);

    input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
    input_method_ash_->OnWillChangeFocusedClient(nullptr, this);
    input_method_ash_->OnDidChangeFocusedClient(nullptr, this);
  }

  {
    // Changes text input type.
    ::testing::InSequence seq;
    EXPECT_CALL(mock_engine, Blur);
    EXPECT_CALL(mock_engine, Focus);
    EXPECT_CALL(mock_engine, SetSurroundingText);

    surrounding_text_ = u"b";
    text_range_ = gfx::Range(0, 1);
    selection_range_ = gfx::Range(0, 0);

    input_type_ = ui::TEXT_INPUT_TYPE_EMAIL;
    input_method_ash_->OnTextInputTypeChanged(this);
  }
  IMEBridge::Get()->SetCurrentEngineHandler(nullptr);
}

TEST_F(InputMethodAshTest, SetCompositionRange_InvalidRange) {
  // Focus on a text field.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Insert some text and place the cursor.
  surrounding_text_ = u"abc";
  text_range_ = gfx::Range(0, 3);
  selection_range_ = gfx::Range(1, 1);

  EXPECT_FALSE(input_method_ash_->SetCompositionRange(0, 4, {}));
  EXPECT_EQ(0U, composition_text_.text.length());
}

TEST_F(InputMethodAshTest,
       SetCompositionRangeWithSelectedTextAccountsForSelection) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetTextAndSelection(u"01234", gfx::Range(1, 4));
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  // before/after are relative to the selection start/end, respectively.
  EXPECT_TRUE(ime.SetCompositionRange(/*before=*/1, /*after=*/1, {}));

  EXPECT_EQ(fake_text_input_client.composition_range(), gfx::Range(0, 5));
  EXPECT_THAT(fake_text_input_client.ime_text_spans(),
              testing::ElementsAre(
                  ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition,
                                  /*start_offset=*/0, /*end_offset=*/5)));
}

TEST_F(InputMethodAshTest, ConfirmComposition_NoComposition) {
  // Focus on a text field.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  input_method_ash_->ConfirmComposition(/* reset_engine */ true);

  EXPECT_TRUE(confirmed_text_.text.empty());
  EXPECT_TRUE(composition_text_.text.empty());
}

TEST_F(InputMethodAshTest, ConfirmComposition_SetComposition) {
  // Focus on a text field.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  CompositionText composition_text;
  composition_text.text = u"hello";
  SetCompositionText(composition_text);
  input_method_ash_->ConfirmComposition(/* reset_engine */ true);

  EXPECT_EQ(u"hello", confirmed_text_.text);
  EXPECT_TRUE(composition_text_.text.empty());
}

TEST_F(InputMethodAshTest, ConfirmComposition_SetCompositionRange) {
  // Focus on a text field.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Place some text.
  surrounding_text_ = u"abc";
  text_range_ = gfx::Range(0, 3);

  // "abc" is in composition. Put the two characters in composition.
  input_method_ash_->SetCompositionRange(0, 2, {});
  input_method_ash_->ConfirmComposition(/* reset_engine */ true);

  EXPECT_EQ(u"ab", confirmed_text_.text);
  EXPECT_TRUE(composition_text_.text.empty());
}

TEST_F(InputMethodAshTest,
       ConfirmComposition_ClientDestroyedInSetCompositionText) {
  auto* client = new SelfDeletingTextInputClient(input_method_ash_.get());
  input_method_ash_->SetFocusedTextInputClient(client);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&event);

  CompositionText comp;
  comp.text = u"hello";
  (static_cast<TextInputTarget*>(input_method_ash_.get()))
      ->UpdateCompositionText(comp, comp.text.length(), /*visible=*/true);

  input_method_ash_->ConfirmComposition(/*reset_engine=*/true);

  EXPECT_EQ(nullptr, input_method_ash_->GetTextInputClient());
}

TEST_F(InputMethodAshTest, SetAutocorrectRange_SuccessfulSet) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  InsertText(u"a",
             TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  bool callback_called = false;
  bool callback_result = false;

  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1), base::BindOnce(
                            [](bool* called, bool* result, bool success) {
                              *called = true;
                              *result = success;
                            },
                            &callback_called, &callback_result));

  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(callback_result);
  EXPECT_EQ(gfx::Range(0, 1), GetAutocorrectRange());
}

TEST_F(InputMethodAshTest, SetAutocorrectRange_FailedSet) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  bool callback_called = false;
  bool callback_result = false;

  // Set range on empty text must fail.
  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1), base::BindOnce(
                            [](bool* called, bool* result, bool success) {
                              *called = true;
                              *result = success;
                            },
                            &callback_called, &callback_result));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(callback_result);
  EXPECT_TRUE(GetAutocorrectRange().is_empty());
}

class InputMethodAshKeyEventTest : public InputMethodAshTest {
 public:
  InputMethodAshKeyEventTest() = default;

  InputMethodAshKeyEventTest(const InputMethodAshKeyEventTest&) = delete;
  InputMethodAshKeyEventTest& operator=(const InputMethodAshKeyEventTest&) =
      delete;

  ~InputMethodAshKeyEventTest() override = default;
};

TEST_F(InputMethodAshKeyEventTest, KeyEventDelayResponseTest) {
  const int kFlags = ui::EF_SHIFT_DOWN;
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, kFlags);

  // Do key event.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  input_method_ash_->DispatchKeyEvent(&event);

  // Check before state.
  const ui::KeyEvent* key_event =
      mock_ime_engine_handler_->last_processed_key_event();
  EXPECT_EQ(1, mock_ime_engine_handler_->process_key_event_call_count());
  EXPECT_EQ(ui::VKEY_A, key_event->key_code());
  EXPECT_EQ(kFlags, key_event->flags());
  EXPECT_EQ(0, input_method_ash_->process_key_event_post_ime_call_count());

  static_cast<TextInputTarget*>(input_method_ash_.get())
      ->CommitText(
          u"A",
          TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(0, inserted_char_);

  // Do callback.
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  // Check the results
  EXPECT_EQ(1, input_method_ash_->process_key_event_post_ime_call_count());
  const ui::KeyEvent stored_event =
      input_method_ash_->process_key_event_post_ime_args().event;
  EXPECT_EQ(ui::VKEY_A, stored_event.key_code());
  EXPECT_EQ(kFlags, stored_event.flags());
  EXPECT_EQ(input_method_ash_->process_key_event_post_ime_args().handled_state,
            ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(L'A', inserted_char_);
}

TEST_F(InputMethodAshKeyEventTest, MultiKeyEventDelayResponseTest) {
  ui::ScopedKeyboardLayout keyboard_layout(ui::KEYBOARD_LAYOUT_ENGLISH_US);

  // Preparation
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  const int kFlags = ui::EF_SHIFT_DOWN;
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_B, kFlags);

  // Do key event.
  input_method_ash_->DispatchKeyEvent(&event);
  const ui::KeyEvent* key_event =
      mock_ime_engine_handler_->last_processed_key_event();
  EXPECT_EQ(ui::VKEY_B, key_event->key_code());
  EXPECT_EQ(kFlags, key_event->flags());

  KeyEventCallback first_callback =
      mock_ime_engine_handler_->last_passed_callback();

  // Do key event again.
  ui::KeyEvent event2(ui::EventType::kKeyPressed, ui::VKEY_C, kFlags);

  input_method_ash_->DispatchKeyEvent(&event2);
  const ui::KeyEvent* key_event2 =
      mock_ime_engine_handler_->last_processed_key_event();
  EXPECT_EQ(ui::VKEY_C, key_event2->key_code());
  EXPECT_EQ(kFlags, key_event2->flags());

  // Check before state.
  EXPECT_EQ(2, mock_ime_engine_handler_->process_key_event_call_count());
  EXPECT_EQ(0, input_method_ash_->process_key_event_post_ime_call_count());

  CompositionText comp;
  comp.text = u"B";
  (static_cast<TextInputTarget*>(input_method_ash_.get()))
      ->UpdateCompositionText(comp, comp.text.length(), true);

  EXPECT_EQ(0, composition_text_.text[0]);

  // Do callback for first key event.
  std::move(first_callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(comp.text, composition_text_.text);

  // Check the results for first key event.
  EXPECT_EQ(1, input_method_ash_->process_key_event_post_ime_call_count());
  ui::KeyEvent stored_event =
      input_method_ash_->process_key_event_post_ime_args().event;
  EXPECT_EQ(ui::VKEY_B, stored_event.key_code());
  EXPECT_EQ(kFlags, stored_event.flags());
  EXPECT_EQ(input_method_ash_->process_key_event_post_ime_args().handled_state,
            ui::ime::KeyEventHandledState::kHandledByIME);
  EXPECT_EQ(0, inserted_char_);

  // Do callback for second key event.
  mock_ime_engine_handler_->last_passed_callback().Run(
      ui::ime::KeyEventHandledState::kNotHandled);

  // Check the results for second key event.
  EXPECT_EQ(2, input_method_ash_->process_key_event_post_ime_call_count());
  stored_event = input_method_ash_->process_key_event_post_ime_args().event;
  EXPECT_EQ(ui::VKEY_C, stored_event.key_code());
  EXPECT_EQ(kFlags, stored_event.flags());
  EXPECT_EQ(input_method_ash_->process_key_event_post_ime_args().handled_state,
            ui::ime::KeyEventHandledState::kNotHandled);

  EXPECT_EQ(L'C', inserted_char_);
}

TEST_F(InputMethodAshKeyEventTest, StopPropagationTest) {
  // Preparation
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  // Do key event with event being stopped propagation.
  stop_propagation_post_ime_ = true;
  ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  eventA.set_character(L'A');
  input_method_ash_->DispatchKeyEvent(&eventA);
  mock_ime_engine_handler_->last_passed_callback().Run(
      ui::ime::KeyEventHandledState::kNotHandled);

  const ui::KeyEvent* key_event =
      mock_ime_engine_handler_->last_processed_key_event();
  EXPECT_EQ(ui::VKEY_A, key_event->key_code());
  EXPECT_EQ(0, inserted_char_);

  // Do key event with event not being stopped propagation.
  stop_propagation_post_ime_ = false;
  input_method_ash_->DispatchKeyEvent(&eventA);
  mock_ime_engine_handler_->last_passed_callback().Run(
      ui::ime::KeyEventHandledState::kNotHandled);

  key_event = mock_ime_engine_handler_->last_processed_key_event();
  EXPECT_EQ(ui::VKEY_A, key_event->key_code());
  EXPECT_EQ(L'A', inserted_char_);
}

TEST_F(InputMethodAshKeyEventTest, DeadKeyPressTest) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent eventA(ui::EventType::kKeyPressed,
                      ui::VKEY_OEM_4,  // '['
                      ui::DomCode::BRACKET_LEFT, 0,
                      ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                      ui::EventTimeForNow());
  input_method_ash_->ProcessKeyEventPostIME(
      &eventA, ui::ime::KeyEventHandledState::kHandledByIME, true);

  const ui::KeyEvent& key_event = dispatched_key_event_;

  EXPECT_EQ(ui::EventType::kKeyPressed, key_event.type());
  EXPECT_EQ(eventA.key_code(), key_event.key_code());
  EXPECT_EQ(eventA.code(), key_event.code());
  EXPECT_EQ(eventA.flags(), key_event.flags());
  EXPECT_EQ(eventA.GetDomKey(), key_event.GetDomKey());
  EXPECT_EQ(eventA.time_stamp(), key_event.time_stamp());
}

TEST_F(InputMethodAshTest, UnhandledDeadKeyForNonTerminalSendsDeadKeys) {
  for (const GURL& url : {
           GURL("chrome-untrusted://emoji"),
           GURL("chrome://crosh"),
           GURL("chrome://terminal"),
       }) {
    FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
    fake_text_input_client.SetUrl(url);
    InputMethodAsh ime(this);
    ime.SetFocusedTextInputClient(&fake_text_input_client);

    ui::KeyEvent key_press(ui::EventType::kKeyPressed,
                           ui::VKEY_OEM_4,  // '['
                           ui::DomCode::BRACKET_LEFT, 0,
                           ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                           ui::EventTimeForNow());
    ime.DispatchKeyEvent(&key_press);
    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kNotHandled);
    const ui::KeyEvent dispatched_key_press = dispatched_key_event_;

    ui::KeyEvent key_release(ui::EventType::kKeyReleased,
                             ui::VKEY_OEM_4,  // '['
                             ui::DomCode::BRACKET_LEFT, 0,
                             ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                             ui::EventTimeForNow());
    ime.DispatchKeyEvent(&key_release);
    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kNotHandled);
    const ui::KeyEvent dispatched_key_release = dispatched_key_event_;

    EXPECT_EQ(dispatched_key_press.type(), ui::EventType::kKeyPressed);
    EXPECT_EQ(dispatched_key_press.key_code(), ui::VKEY_OEM_4);
    EXPECT_EQ(dispatched_key_press.code(), ui::DomCode::BRACKET_LEFT);
    EXPECT_EQ(dispatched_key_press.GetDomKey(),
              ui::DomKey::DeadKeyFromCombiningCharacter('^'));
    EXPECT_EQ(dispatched_key_release.type(), ui::EventType::kKeyReleased);
    EXPECT_EQ(dispatched_key_release.key_code(), ui::VKEY_OEM_4);
    EXPECT_EQ(dispatched_key_release.code(), ui::DomCode::BRACKET_LEFT);
    EXPECT_EQ(dispatched_key_release.GetDomKey(),
              ui::DomKey::DeadKeyFromCombiningCharacter('^'));
  }
}

TEST_F(InputMethodAshTest, UnhandledDeadKeyForTerminalSendsDeadKeys) {
  for (const GURL& url : {
           GURL("chrome-untrusted://crosh"),
           GURL("chrome-untrusted://croshy"),
           GURL("chrome-untrusted://crosh/"),
           GURL("chrome-untrusted://crosh/a?b=1&c=2#d"),
           GURL("chrome-untrusted://terminal"),
           GURL("chrome-untrusted://terminaly"),
           GURL("chrome-untrusted://terminal/"),
           GURL("chrome-untrusted://terminal/a?b=1&c=2#d"),
       }) {
    FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
    fake_text_input_client.SetUrl(url);
    InputMethodAsh ime(this);
    ime.SetFocusedTextInputClient(&fake_text_input_client);

    ui::KeyEvent key_press(ui::EventType::kKeyPressed,
                           ui::VKEY_OEM_4,  // '['
                           ui::DomCode::BRACKET_LEFT, 0,
                           ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                           ui::EventTimeForNow());
    ime.DispatchKeyEvent(&key_press);
    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kNotHandled);
    const ui::KeyEvent dispatched_key_press = dispatched_key_event_;

    ui::KeyEvent key_release(ui::EventType::kKeyReleased,
                             ui::VKEY_OEM_4,  // '['
                             ui::DomCode::BRACKET_LEFT, 0,
                             ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                             ui::EventTimeForNow());
    ime.DispatchKeyEvent(&key_release);
    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kNotHandled);
    const ui::KeyEvent dispatched_key_release = dispatched_key_event_;

    EXPECT_EQ(dispatched_key_press.type(), ui::EventType::kKeyPressed);
    EXPECT_EQ(dispatched_key_press.key_code(), ui::VKEY_OEM_4);
    EXPECT_EQ(dispatched_key_press.code(), ui::DomCode::BRACKET_LEFT);
    EXPECT_EQ(dispatched_key_press.GetDomKey(),
              ui::DomKey::DeadKeyFromCombiningCharacter('^'));
    EXPECT_EQ(dispatched_key_release.type(), ui::EventType::kKeyReleased);
    EXPECT_EQ(dispatched_key_release.key_code(), ui::VKEY_OEM_4);
    EXPECT_EQ(dispatched_key_release.code(), ui::DomCode::BRACKET_LEFT);
    EXPECT_EQ(dispatched_key_release.GetDomKey(),
              ui::DomKey::DeadKeyFromCombiningCharacter('^'));
  }
}

TEST_F(InputMethodAshTest, DeadKeyHandledByAssistiveSendsProcessKey) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetUrl(GURL("chrome-untrusted://crosh"));
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ui::KeyEvent key_press(ui::EventType::kKeyPressed,
                         ui::VKEY_OEM_4,  // '['
                         ui::DomCode::BRACKET_LEFT, 0,
                         ui::DomKey::DeadKeyFromCombiningCharacter('^'),
                         ui::EventTimeForNow());
  ime.DispatchKeyEvent(&key_press);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByAssistiveSuggester);
  const ui::KeyEvent dispatched_key_press = dispatched_key_event_;

  EXPECT_EQ(dispatched_key_press.type(), ui::EventType::kKeyPressed);
  EXPECT_EQ(dispatched_key_press.key_code(), ui::VKEY_PROCESSKEY);
  EXPECT_EQ(dispatched_key_press.code(), ui::DomCode::BRACKET_LEFT);
  EXPECT_EQ(dispatched_key_press.GetDomKey(), ui::DomKey::PROCESS);
}

TEST_F(InputMethodAshKeyEventTest, KeyboardImeFlags) {
  // Preparation.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  {
    ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A,
                        ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                        ui::EventTimeForNow());
    input_method_ash_->ProcessKeyEventPostIME(
        &eventA, ui::ime::KeyEventHandledState::kHandledByIME, true);

    const ui::KeyEvent& key_event = dispatched_key_event_;
    EXPECT_EQ(ui::kPropertyKeyboardImeHandledFlag,
              ui::GetKeyboardImeFlags(key_event));
  }

  {
    ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A,
                        ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                        ui::EventTimeForNow());
    input_method_ash_->ProcessKeyEventPostIME(
        &eventA, ui::ime::KeyEventHandledState::kNotHandled, true);

    const ui::KeyEvent& key_event = dispatched_key_event_;
    EXPECT_EQ(ui::kPropertyKeyboardImeIgnoredFlag,
              ui::GetKeyboardImeFlags(key_event));
  }
}

TEST_F(InputMethodAshKeyEventTest, HandledKeyEventDoesNotSuppressAutoRepeat) {
  // Preparation.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  {
    ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A,
                        ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                        ui::EventTimeForNow());
    input_method_ash_->ProcessKeyEventPostIME(
        &eventA, ui::ime::KeyEventHandledState::kHandledByIME,
        /*stopped_propagation=*/true);

    EXPECT_FALSE(
        ui::HasKeyEventSuppressAutoRepeat(*dispatched_key_event_.properties()));
  }

  {
    ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A,
                        ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                        ui::EventTimeForNow());
    input_method_ash_->ProcessKeyEventPostIME(
        &eventA, ui::ime::KeyEventHandledState::kHandledByAssistiveSuggester,
        /*stopped_propagation=*/true);

    EXPECT_FALSE(
        ui::HasKeyEventSuppressAutoRepeat(*dispatched_key_event_.properties()));
  }
}

TEST_F(InputMethodAshKeyEventTest,
       NotHandledKeyEventDoesNotSuppressAutoRepeat) {
  // Preparation.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                      0, ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
  input_method_ash_->ProcessKeyEventPostIME(
      &eventA, ui::ime::KeyEventHandledState::kNotHandled,
      /*stopped_propagation=*/false);

  EXPECT_FALSE(
      ui::HasKeyEventSuppressAutoRepeat(*dispatched_key_event_.properties()));
}

TEST_F(InputMethodAshKeyEventTest,
       NotHandledSuppressKeyEventSuppressesAutoRepeat) {
  // Preparation.
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent eventA(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                      0, ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
  input_method_ash_->ProcessKeyEventPostIME(
      &eventA, ui::ime::KeyEventHandledState::kNotHandledSuppressAutoRepeat,
      /*stopped_propagation=*/false);

  EXPECT_TRUE(
      ui::HasKeyEventSuppressAutoRepeat(*dispatched_key_event_.properties()));
}

TEST_F(InputMethodAshKeyEventTest,
       SingleCharAssistiveSuggesterKeyEventDispatchesProcessKey) {
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;

  input_method_ash_->OnTextInputTypeChanged(this);
  input_method_ash_->DispatchKeyEvent(&event);
  static_cast<TextInputTarget*>(input_method_ash_.get())
      ->CommitText(
          u"b",
          TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByAssistiveSuggester);

  const ui::KeyEvent& key_event = dispatched_key_event_;
  EXPECT_EQ(ui::EventType::kKeyPressed, key_event.type());
  EXPECT_EQ(ui::VKEY_PROCESSKEY, key_event.key_code());
  EXPECT_EQ(event.code(), key_event.code());
  EXPECT_EQ(event.flags(), key_event.flags());
  EXPECT_EQ(ui::DomKey::PROCESS, key_event.GetDomKey());
  EXPECT_EQ(event.time_stamp(), key_event.time_stamp());
  EXPECT_EQ(ui::kPropertyKeyboardImeHandledFlag,
            ui::GetKeyboardImeFlags(key_event));
}

TEST_F(InputMethodAshKeyEventTest, JP106KeyTest) {
  ui::KeyEvent eventConvert(ui::EventType::kKeyPressed, ui::VKEY_CONVERT,
                            ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&eventConvert);
  EXPECT_FALSE(input_method_manager_->get()->state()->is_jp_kbd());
  EXPECT_TRUE(input_method_manager_->get()->state()->is_jp_ime());

  ui::KeyEvent eventNonConvert(ui::EventType::kKeyPressed, ui::VKEY_NONCONVERT,
                               ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&eventNonConvert);
  EXPECT_TRUE(input_method_manager_->get()->state()->is_jp_kbd());
  EXPECT_FALSE(input_method_manager_->get()->state()->is_jp_ime());

  ui::KeyEvent eventDbeSbc(ui::EventType::kKeyPressed, ui::VKEY_DBE_SBCSCHAR,
                           ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&eventDbeSbc);
  EXPECT_FALSE(input_method_manager_->get()->state()->is_jp_kbd());
  EXPECT_TRUE(input_method_manager_->get()->state()->is_jp_ime());

  ui::KeyEvent eventDbeDbc(ui::EventType::kKeyPressed, ui::VKEY_DBE_DBCSCHAR,
                           ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&eventDbeDbc);
  EXPECT_TRUE(input_method_manager_->get()->state()->is_jp_kbd());
  EXPECT_FALSE(input_method_manager_->get()->state()->is_jp_ime());
}

TEST_F(InputMethodAshKeyEventTest, SetAutocorrectRangeRunsAfterKeyEvent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  input_method_ash_->CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  bool callback_called = false;
  bool callback_result = false;

  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1), base::BindOnce(
                            [](bool* called, bool* result, bool success) {
                              *called = true;
                              *result = success;
                            },
                            &callback_called, &callback_result));
  EXPECT_FALSE(callback_called);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(gfx::Range(0, 1), GetAutocorrectRange());
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(callback_result);
}

TEST_F(InputMethodAshKeyEventTest, SetAutocorrectRangeRunsAfterCommitText) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  input_method_ash_->DispatchKeyEvent(&event);

  input_method_ash_->CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  bool callback_called = false;
  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1),
      base::BindOnce([](bool* called, bool result) { *called = true; },
                     (&callback_called)));
  EXPECT_FALSE(callback_called);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(L'a', inserted_char_);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(gfx::Range(0, 1), GetAutocorrectRange());
}

TEST_F(InputMethodAshKeyEventTest,
       SetAutocorrectRangeCallsCallbackOnFailureAfterKeyEvent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  input_method_ash_->CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  // Disable autocorrect range to make it return false.
  set_autocorrect_enabled(false);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  bool callback_called = false;
  bool callback_result = false;

  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1), base::BindOnce(
                            [](bool* called, bool* result, bool success) {
                              *called = true;
                              *result = success;
                            },
                            &callback_called, &callback_result));
  EXPECT_FALSE(callback_called);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(gfx::Range(), GetAutocorrectRange());
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(callback_result);
}

TEST_F(
    InputMethodAshKeyEventTest,
    LatestSetAutocorrectRangeOverridesPreviousRequestsWhileHandlingKeyEvent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);
  input_method_ash_->CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  bool first_set_callback_called = false;
  bool first_set_callback_result = false;
  bool second_set_callback_called = false;
  bool second_set_callback_result = false;

  auto set_range_callback = [](bool* called, bool* result, bool success) {
    *called = true;
    *result = success;
  };

  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1),
      base::BindOnce(set_range_callback, &first_set_callback_called,
                     &first_set_callback_result));
  EXPECT_FALSE(first_set_callback_called);

  // Override first call.
  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1),
      base::BindOnce(set_range_callback, &second_set_callback_called,
                     &second_set_callback_result));
  EXPECT_FALSE(second_set_callback_called);
  EXPECT_TRUE(first_set_callback_called);
  EXPECT_FALSE(first_set_callback_result);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(gfx::Range(0, 1), GetAutocorrectRange());
  EXPECT_TRUE(second_set_callback_result);
}

TEST_F(InputMethodAshKeyEventTest,
       MultipleCommitTextsWhileHandlingKeyEventCoalescesIntoOne) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  ime.DispatchKeyEvent(&event);
  ime.CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime.CommitText(
      u"b", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime.CommitText(
      u"cde", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(fake_text_input_client.text(), u"abcde");
  EXPECT_EQ(fake_text_input_client.selection(), gfx::Range(5, 5));
}

TEST_F(InputMethodAshKeyEventTest,
       MultipleCommitTextsWhileHandlingKeyEventCoalescesByCaretBehavior) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  ime.DispatchKeyEvent(&event);
  ime.CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
  ime.CommitText(
      u"b", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime.CommitText(
      u"c", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime.CommitText(
      u"d", TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
  ime.CommitText(
      u"e", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(fake_text_input_client.text(), u"bceda");
  EXPECT_EQ(fake_text_input_client.selection(), gfx::Range(3, 3));
}

TEST_F(InputMethodAshKeyEventTest, CommitTextEmptyRunsAfterKeyEvent) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);
  ui::CompositionText composition;
  composition.text = u"hello";
  ime.UpdateCompositionText(composition, /*cursor_pos=*/5, /*visible=*/true);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  ime.DispatchKeyEvent(&event);
  ime.CommitText(
      u"", TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(fake_text_input_client.text(), u"");
  EXPECT_FALSE(fake_text_input_client.HasCompositionText());
  EXPECT_EQ(fake_text_input_client.selection(), gfx::Range(0, 0));
}

TEST_F(InputMethodAshTest, CommitTextReplacesSelection) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetTextAndSelection(u"hello", gfx::Range(0, 5));
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ime.CommitText(
      u"", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(fake_text_input_client.text(), u"");
}

TEST_F(InputMethodAshTest, ResetsEngineWithComposition) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  fake_text_input_client.SetTextAndSelection(u"hello ", gfx::Range(6, 6));
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ui::CompositionText composition;
  composition.text = u"world";
  ime.UpdateCompositionText(composition, /*cursor_pos=*/5, /*visible=*/true);
  ime.CancelComposition(&fake_text_input_client);

  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);
}

TEST_F(InputMethodAshTest, DoesNotResetEngineWithNoComposition) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ime.CommitText(
      u"hello",
      TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime.CancelComposition(&fake_text_input_client);

  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 0);
}

TEST_F(InputMethodAshTest, CommitTextThenKeyEventOnlyInsertsOnce) {
  FakeTextInputClient fake_text_input_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&fake_text_input_client);

  ime.CommitText(
      u"a", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A,
                     ui::EF_NONE, ui::DomKey::FromCharacter('a'),
                     ui::EventTimeForNow());
  ime.DispatchKeyEvent(&event);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(fake_text_input_client.text(), u"a");
}

TEST_F(InputMethodAshTest, CommitTextIgnoresClientDestroyedDuringDispatch) {
  auto client = std::make_unique<FakeTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(client.get());

  // Simulates the focused client being destroyed while the fabricated key
  // event is being dispatched.
  on_dispatch_key_event_post_ime_ = base::BindLambdaForTesting([&] {
    ime.DetachTextInputClient(client.get());
    client.reset();
  });
  ime.CommitText(
      u"abc", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(ime.GetTextInputClient(), nullptr);
}

TEST_F(InputMethodAshTest, CommitTextIgnoresClientChangedDuringDispatch) {
  FakeTextInputClient old_client(ui::TEXT_INPUT_TYPE_TEXT);
  FakeTextInputClient new_client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&old_client);

  // Simulates the focus moving to a different client while the fabricated
  // key event is being dispatched.
  on_dispatch_key_event_post_ime_ = base::BindLambdaForTesting(
      [&] { ime.SetFocusedTextInputClient(&new_client); });
  ime.CommitText(
      u"abc", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(old_client.text(), u"");
  EXPECT_EQ(new_client.text(), u"");

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest,
       CommitTextIgnoresClientRecreatedAtSameAddressDuringDispatch) {
  alignas(FakeTextInputClient) char client_storage[sizeof(FakeTextInputClient)];
  auto* client =
      new (client_storage) FakeTextInputClient(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(client);

  // Simulates the focused client being destroyed and a new client being
  // allocated at the exact same memory address while the fabricated key event
  // is being dispatched.
  on_dispatch_key_event_post_ime_ = base::BindLambdaForTesting([&] {
    ime.DetachTextInputClient(client);
    client->~FakeTextInputClient();
    client = new (client_storage) FakeTextInputClient(ui::TEXT_INPUT_TYPE_TEXT);
    ime.SetFocusedTextInputClient(client);
  });
  ime.CommitText(
      u"abc", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(client->text(), u"");

  ime.SetFocusedTextInputClient(nullptr);
  client->~FakeTextInputClient();
}

TEST_F(InputMethodAshTest,
       UpdateCompositionTextIgnoresClientDestroyedDuringDispatch) {
  auto client = std::make_unique<FakeTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(client.get());

  // Simulates the focused client being destroyed while the fabricated key
  // event is being dispatched.
  on_dispatch_key_event_post_ime_ = base::BindLambdaForTesting([&] {
    ime.DetachTextInputClient(client.get());
    client.reset();
  });
  CompositionText composition;
  composition.text = u"abc";
  ime.UpdateCompositionText(composition, /*cursor_pos=*/3, /*visible=*/true);

  EXPECT_EQ(ime.GetTextInputClient(), nullptr);
}

TEST_F(InputMethodAshTest,
       UpdateCompositionTextIgnoresCompositionCanceledDuringDispatch) {
  FakeTextInputClient client(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&client);

  // Simulates the composition being canceled while the fabricated key event
  // is being dispatched.
  on_dispatch_key_event_post_ime_ =
      base::BindLambdaForTesting([&] { ime.CancelComposition(&client); });
  CompositionText composition;
  composition.text = u"abc";
  ime.UpdateCompositionText(composition, /*cursor_pos=*/3, /*visible=*/true);

  EXPECT_FALSE(client.HasCompositionText());

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest,
       HidePreeditTextIgnoresClientDestroyedDuringDispatch) {
  auto client = std::make_unique<FakeTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT);
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(client.get());
  CompositionText composition;
  composition.text = u"abc";
  ime.UpdateCompositionText(composition, /*cursor_pos=*/3, /*visible=*/true);
  ASSERT_TRUE(client->HasCompositionText());

  // Simulates the focused client being destroyed while the fabricated key
  // event is being dispatched.
  on_dispatch_key_event_post_ime_ = base::BindLambdaForTesting([&] {
    ime.DetachTextInputClient(client.get());
    client.reset();
  });
  ime.UpdateCompositionText(CompositionText(), /*cursor_pos=*/0,
                            /*visible=*/false);

  EXPECT_EQ(ime.GetTextInputClient(), nullptr);
}

TEST_F(InputMethodAshTest, AddsAndClearsGrammarFragments) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  std::vector<ui::GrammarFragment> fragments;
  fragments.emplace_back(gfx::Range(0, 1), "fake");
  fragments.emplace_back(gfx::Range(3, 10), "test");
  input_method_ash_->AddGrammarFragments(fragments);
  EXPECT_EQ(get_grammar_fragments(), fragments);
  input_method_ash_->ClearGrammarFragments(gfx::Range(0, 10));
  EXPECT_EQ(get_grammar_fragments().size(), 0u);
}

TEST_F(InputMethodAshTest, GetsGrammarFragments) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  ui::GrammarFragment fragment(gfx::Range(0, 5), "fake");
  input_method_ash_->AddGrammarFragments({fragment});

  input_method_ash_->SetEditableSelectionRange(gfx::Range(3, 3));
  EXPECT_EQ(input_method_ash_->GetGrammarFragmentAtCursor(), fragment);
  input_method_ash_->SetEditableSelectionRange(gfx::Range(2, 4));
  EXPECT_EQ(input_method_ash_->GetGrammarFragmentAtCursor(), fragment);

  input_method_ash_->SetEditableSelectionRange(gfx::Range(7, 7));
  EXPECT_EQ(input_method_ash_->GetGrammarFragmentAtCursor(), std::nullopt);
  input_method_ash_->SetEditableSelectionRange(gfx::Range(4, 7));
  EXPECT_EQ(input_method_ash_->GetGrammarFragmentAtCursor(), std::nullopt);
}

TEST_F(InputMethodAshTest, GetSurroundingTextInfoInTextField) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"abcdef";
  text_range_ = gfx::Range(0, 6);
  selection_range_ = gfx::Range(3, 3);

  SurroundingTextInfo info = input_method_ash_->GetSurroundingTextInfo();
  EXPECT_EQ(info.surrounding_text, u"abcdef");
  EXPECT_EQ(info.selection_range, gfx::Range(3, 3));
  EXPECT_EQ(info.offset, 0u);
}

TEST_F(InputMethodAshTest, GetSurroundingTextInfoInPasswordField) {
  input_type_ = ui::TEXT_INPUT_TYPE_PASSWORD;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"secretpassword";
  text_range_ = gfx::Range(0, 14);
  selection_range_ = gfx::Range(14, 14);

  SurroundingTextInfo info = input_method_ash_->GetSurroundingTextInfo();
  EXPECT_TRUE(info.surrounding_text.empty());
}

TEST_F(InputMethodAshTest, GetSurroundingTextInfoInNoneField) {
  input_type_ = ui::TEXT_INPUT_TYPE_NONE;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"sometext";
  text_range_ = gfx::Range(0, 8);
  selection_range_ = gfx::Range(0, 0);

  SurroundingTextInfo info = input_method_ash_->GetSurroundingTextInfo();
  EXPECT_TRUE(info.surrounding_text.empty());
}

TEST_F(InputMethodAshKeyEventTest,
       PipelinedKeyEventsHandledByImeDoNotDropCommits) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent event1(ui::EventType::kKeyPressed, ui::VKEY_T, ui::DomCode::US_T,
                      ui::EF_NONE, ui::DomKey::FromCharacter('t'),
                      ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event1);
  KeyEventCallback first_callback =
      mock_ime_engine_handler_->last_passed_callback();

  ui::KeyEvent event2(ui::EventType::kKeyPressed, ui::VKEY_E, ui::DomCode::US_E,
                      ui::EF_NONE, ui::DomKey::FromCharacter('e'),
                      ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event2);
  KeyEventCallback second_callback =
      mock_ime_engine_handler_->last_passed_callback();

  // First key event completes in the IME engine.
  input_method_ash_->ConfirmComposition(/*reset_engine=*/false);
  input_method_ash_->CommitText(
      u"t", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_EQ(0, inserted_char_);
  std::move(first_callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(u't', inserted_char_);
  EXPECT_TRUE(inserted_text_.empty());
  EXPECT_EQ(dispatched_key_event_.key_code(), ui::VKEY_T);

  inserted_char_ = 0;

  // Second key event is still in flight; its commit should remain buffered
  // until its ProcessKeyEvent callback runs, and then dispatch the real key
  // event rather than a fabricated VKEY_PROCESSKEY.
  input_method_ash_->ConfirmComposition(/*reset_engine=*/false);
  input_method_ash_->CommitText(
      u"e", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_EQ(0, inserted_char_);
  EXPECT_TRUE(inserted_text_.empty());

  std::move(second_callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(u'e', inserted_char_);
  EXPECT_TRUE(inserted_text_.empty());
  EXPECT_EQ(dispatched_key_event_.key_code(), ui::VKEY_E);
}

TEST_F(InputMethodAshKeyEventTest,
       DroppedKeyEventCallbackDiscardsBufferedResultsAndUnblocksCommits) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent event1(ui::EventType::kKeyPressed, ui::VKEY_T, ui::DomCode::US_T,
                      ui::EF_NONE, ui::DomKey::FromCharacter('t'),
                      ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event1);
  KeyEventCallback dropped_callback =
      mock_ime_engine_handler_->last_passed_callback();

  // Buffer IME operations while the key event is in flight.
  input_method_ash_->CommitText(
      u"stale",
      TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  input_method_ash_->SetComposingRange(0, 1, {});
  std::optional<bool> autocorrect_result;
  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 1), base::BindOnce([](std::optional<bool>* out,
                                          bool result) { *out = result; },
                                       &autocorrect_result));
  EXPECT_FALSE(autocorrect_result.has_value());

  // Drop the callback without invoking it (e.g. when InputMethodEngine
  // discards a callback after the input context changes).
  dropped_callback.Reset();

  // Buffered autocorrect callback should be resolved with false and buffered
  // operations discarded.
  EXPECT_EQ(false, autocorrect_result);
  EXPECT_TRUE(inserted_text_.empty());

  // Subsequent non-key-event commits (such as virtual keyboard or candidate
  // selection) should be committed immediately rather than buffered forever.
  input_method_ash_->CommitText(
      u"x", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_EQ(u"x", inserted_text_);
}

TEST_F(InputMethodAshKeyEventTest,
       ConfirmCompositionAppliesPendingCompositionRangeWhileHandlingKeyEvent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"abc";
  text_range_ = gfx::Range(0, 3);
  selection_range_ = gfx::Range(0, 0);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                     ui::DomCode::SPACE, ui::EF_NONE,
                     ui::DomKey::FromCharacter(' '), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  EXPECT_TRUE(
      input_method_ash_->SetCompositionRange(/*before=*/0, /*after=*/2, {}));
  input_method_ash_->ConfirmComposition(/*reset_engine=*/true);

  EXPECT_EQ(u"ab", confirmed_text_.text);
  EXPECT_TRUE(composition_text_.text.empty());
  EXPECT_EQ(1, mock_ime_engine_handler_->reset_call_count());

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_TRUE(composition_text_.text.empty());
}

TEST_F(InputMethodAshKeyEventTest,
       CancelCompositionResetsEngineWhenPendingCompositionRangePresent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"abc";
  text_range_ = gfx::Range(0, 3);
  selection_range_ = gfx::Range(0, 0);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                     ui::DomCode::SPACE, ui::EF_NONE,
                     ui::DomKey::FromCharacter(' '), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  EXPECT_TRUE(
      input_method_ash_->SetCompositionRange(/*before=*/0, /*after=*/2, {}));
  input_method_ash_->CancelComposition(this);

  EXPECT_EQ(1, mock_ime_engine_handler_->reset_call_count());

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_TRUE(composition_text_.text.empty());
}

TEST_F(InputMethodAshKeyEventTest,
       ConfirmCompositionPreservesPendingCommitWhenPendingCompositionPresent) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                     ui::DomCode::SPACE, ui::EF_NONE,
                     ui::DomKey::FromCharacter(' '), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  CompositionText composition;
  composition.text = u"abc";
  input_method_ash_->UpdateCompositionText(composition, /*cursor_pos=*/3,
                                           /*visible=*/true);
  input_method_ash_->CommitText(
      u" ", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  input_method_ash_->ConfirmComposition(/*reset_engine=*/false);

  EXPECT_EQ(u"abc", confirmed_text_.text);
  EXPECT_EQ(0, inserted_char_);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(u' ', inserted_char_);
}

TEST_F(InputMethodAshKeyEventTest,
       FocusChangeToPasswordDoesNotLeakPendingCommitFromPreviousClient) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                     ui::DomCode::SPACE, ui::EF_NONE,
                     ui::DomKey::FromCharacter(' '), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);

  CompositionText composition;
  composition.text = u"abc";
  input_method_ash_->UpdateCompositionText(composition, /*cursor_pos=*/3,
                                           /*visible=*/true);
  input_method_ash_->CommitText(
      u"xy", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  // Moving focus to a password client confirms composition on `this` and must
  // not leak `pending_commit_` into `password_client`.
  FakeTextInputClient password_client(ui::TEXT_INPUT_TYPE_PASSWORD);
  input_method_ash_->SetFocusedTextInputClient(&password_client);
  EXPECT_EQ(u"abc", confirmed_text_.text);

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(u"", password_client.text());
  input_method_ash_->SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshTest,
       SetComposingRangeRejectedWhenNotCoveringNonEmptySelection) {
  FakeTextInputClient client(ui::TEXT_INPUT_TYPE_TEXT);
  client.SetTextAndSelection(u"New folder", gfx::Range(0, 10));
  InputMethodAsh ime(this);
  ime.SetFocusedTextInputClient(&client);

  EXPECT_FALSE(ime.SetComposingRange(4, 10, {}));
  EXPECT_EQ(client.composition_range(), gfx::Range());
  EXPECT_EQ(client.selection(), gfx::Range(0, 10));
  ime.CancelComposition(&client);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 0);

  // Reversed selection and strict-superset composition ranges should also work.
  client.SetTextAndSelection(u"New folder", gfx::Range(10, 4));
  EXPECT_FALSE(ime.SetComposingRange(0, 4, {}));
  EXPECT_TRUE(ime.SetComposingRange(0, 10, {}));
  EXPECT_EQ(client.composition_range(), gfx::Range(0, 10));

  // An empty composition range clears existing composition even while a
  // non-empty selection is active, without modifying the selection.
  EXPECT_TRUE(ime.SetComposingRange(10, 10, {}));
  EXPECT_TRUE(client.composition_range().is_empty());
  EXPECT_EQ(client.selection(), gfx::Range(10, 4));
  ime.CancelComposition(&client);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 0);

  ime.SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshKeyEventTest,
       DeferredPendingCompositionRangeSkippedWhenSelectionExpands) {
  FakeTextInputClient client(ui::TEXT_INPUT_TYPE_TEXT);
  input_method_ash_->SetFocusedTextInputClient(&client);

  // Case 1: Key event completes while the expanded [0, 10] selection is active,
  // before a subsequent `CommitText()` arrives.
  client.SetTextAndSelection(u"New folder", gfx::Range(10, 10));
  ui::KeyEvent event1(ui::EventType::kKeyPressed, ui::VKEY_E, ui::DomCode::US_E,
                      ui::EF_NONE, ui::DomKey::FromCharacter('e'),
                      ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event1);
  KeyEventCallback callback1 = mock_ime_engine_handler_->last_passed_callback();
  EXPECT_TRUE(input_method_ash_->SetComposingRange(4, 10, {}));
  client.SetTextAndSelection(u"New folder", gfx::Range(0, 10));
  std::move(callback1).Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(client.composition_range(), gfx::Range());
  EXPECT_EQ(client.selection(), gfx::Range(0, 10));
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);
  input_method_ash_->CancelComposition(&client);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);

  input_method_ash_->CommitText(
      u"ab", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_EQ(client.text(), u"ab");

  // Case 2: A stale `SetComposingRange()` is buffered before `CommitText()`
  // during the same key event, selection expands to [0, 10], and the stale
  // range fits inside the newly committed text.
  struct BufferedCommitCase {
    uint32_t range_start;
    uint32_t range_end;
    const char16_t* committed_text;
  };
  static constexpr BufferedCommitCase kCases[] = {
      {0, 2, u"ab"},
      {4, 10, u"Renamed folder"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(UTF16ToUTF8(test_case.committed_text));
    const int resets_before = mock_ime_engine_handler_->reset_call_count();
    client.SetTextAndSelection(u"New folder", gfx::Range(10, 10));
    ui::KeyEvent key_event(
        ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A, ui::EF_NONE,
        ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&key_event);
    KeyEventCallback callback =
        mock_ime_engine_handler_->last_passed_callback();
    EXPECT_TRUE(input_method_ash_->SetComposingRange(test_case.range_start,
                                                     test_case.range_end, {}));
    client.SetTextAndSelection(u"New folder", gfx::Range(0, 10));
    input_method_ash_->CommitText(
        test_case.committed_text,
        TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
    std::move(callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

    EXPECT_EQ(client.text(), test_case.committed_text);
    EXPECT_EQ(client.composition_range(), gfx::Range());
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), resets_before + 1);
    input_method_ash_->CancelComposition(&client);
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), resets_before + 1);
  }

  input_method_ash_->SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshKeyEventTest,
       ConfirmCompositionSkipsPendingCompositionRangeWhenSelectionExpands) {
  FakeTextInputClient client(ui::TEXT_INPUT_TYPE_TEXT);
  client.SetTextAndSelection(u"New folder", gfx::Range(10, 10));
  input_method_ash_->SetFocusedTextInputClient(&client);

  ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_1,
                     ui::DomCode::DIGIT1, ui::EF_NONE,
                     ui::DomKey::FromCharacter('1'), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&event);
  KeyEventCallback callback = mock_ime_engine_handler_->last_passed_callback();
  EXPECT_TRUE(input_method_ash_->SetComposingRange(4, 10, {}));

  client.SetTextAndSelection(u"New folder", gfx::Range(0, 10));
  // Completing the key event as unhandled triggers
  // `ConfirmComposition(/*reset_engine=*/true)` in `ProcessKeyEventDone()`.
  std::move(callback).Run(ui::ime::KeyEventHandledState::kNotHandled);

  EXPECT_EQ(client.composition_range(), gfx::Range());
  EXPECT_EQ(client.selection(), gfx::Range(0, 10));
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);
  input_method_ash_->CancelComposition(&client);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);

  input_method_ash_->SetFocusedTextInputClient(nullptr);
}

TEST_F(InputMethodAshKeyEventTest,
       DeferredSetComposingRangeMarksComposingTextForSubsequentCommit) {
  input_type_ = ui::TEXT_INPUT_TYPE_TEXT;
  input_method_ash_->OnTextInputTypeChanged(this);

  surrounding_text_ = u"folder";
  text_range_ = gfx::Range(0, 6);
  selection_range_ = gfx::Range(6, 6);

  auto apply_deferred_composing_range = [&](uint32_t start, uint32_t end) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_R,
                       ui::DomCode::US_R, ui::EF_NONE,
                       ui::DomKey::FromCharacter('r'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&event);
    EXPECT_TRUE(input_method_ash_->SetComposingRange(start, end, {}));
    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kHandledByIME);
  };

  apply_deferred_composing_range(0, 6);
  EXPECT_EQ(composition_text_.text, u"folder");

  // A subsequent single-character `CommitText()` while composition is active
  // must use `InsertText()` (replacing the composition) rather than
  // `InsertChar()`.
  ui::KeyEvent commit_event(
      ui::EventType::kKeyPressed, ui::VKEY_1, ui::DomCode::DIGIT1, ui::EF_NONE,
      ui::DomKey::FromCharacter('1'), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&commit_event);
  input_method_ash_->CommitText(
      u"1", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_EQ(dispatched_key_event_.key_code(), ui::VKEY_PROCESSKEY);
  EXPECT_EQ(inserted_text_, u"1");
  EXPECT_EQ(inserted_char_, 0);
  input_method_ash_->CancelComposition(this);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 0);

  // Canceling composition after a deferred `SetComposingRange()` callback
  // finishes should also reset the engine.
  apply_deferred_composing_range(0, 6);
  input_method_ash_->CancelComposition(this);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);

  // An empty deferred `SetComposingRange()` clears `composing_text_`.
  apply_deferred_composing_range(0, 6);
  apply_deferred_composing_range(6, 6);
  input_method_ash_->CancelComposition(this);
  EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), 1);
}

TEST_F(InputMethodAshKeyEventTest,
       DeferredPendingCompositionRangeSkippedWhenCommitCreatesSelection) {
  class InlineAutocompleteTextInputClient : public FakeTextInputClient {
   public:
    explicit InlineAutocompleteTextInputClient(
        std::u16string autocomplete_suffix)
        : FakeTextInputClient(ui::TEXT_INPUT_TYPE_TEXT),
          autocomplete_suffix_(std::move(autocomplete_suffix)) {}

    // ui::TextInputClient:
    void InsertText(const std::u16string& text,
                    InsertTextCursorBehavior cursor_behavior) override {
      FakeTextInputClient::InsertText(text, cursor_behavior);
      AppendInlineAutocomplete();
    }

    void InsertChar(const ui::KeyEvent& event) override {
      InsertText(std::u16string(1, event.GetCharacter()),
                 InsertTextCursorBehavior::kMoveCursorAfterText);
    }

   private:
    void AppendInlineAutocomplete() {
      const size_t caret = selection().end();
      const std::u16string completed = text() + autocomplete_suffix_;
      SetTextAndSelection(completed, gfx::Range(caret, completed.length()));
    }

    const std::u16string autocomplete_suffix_;
  };

  struct CommitCase {
    const char16_t* committed_text;
    const char16_t* autocomplete_suffix;
    uint32_t range_end;
    const char16_t* expected_text;
    gfx::Range expected_selection;
    gfx::Range expected_composition_range;
  };
  static constexpr CommitCase kCases[] = {
      // Single-character `CommitText()` (`InsertChar()` path) creates a new
      // inline autocomplete selection [1, 10] not covered by [0, 1].
      {u"g", u"oogle.com", 1, u"google.com", gfx::Range(1, 10), gfx::Range()},
      // Multi-character `CommitText()` (`InsertText()` path) creates a new
      // inline autocomplete selection [2, 10] not covered by [0, 2].
      {u"go", u"ogle.com", 2, u"google.com", gfx::Range(2, 10), gfx::Range()},
      // When the buffered composition range covers the post-commit selection,
      // it is still applied.
      {u"go", u"ogle.com", 10, u"google.com", gfx::Range(2, 10),
       gfx::Range(0, 10)},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message() << UTF16ToUTF8(test_case.committed_text)
                                    << " [0, " << test_case.range_end << ")");
    const int resets_before = mock_ime_engine_handler_->reset_call_count();
    InlineAutocompleteTextInputClient client(test_case.autocomplete_suffix);
    input_method_ash_->SetFocusedTextInputClient(&client);

    ui::KeyEvent key_event(
        ui::EventType::kKeyPressed, ui::VKEY_G, ui::DomCode::US_G, ui::EF_NONE,
        ui::DomKey::FromCharacter('g'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&key_event);
    KeyEventCallback callback =
        mock_ime_engine_handler_->last_passed_callback();
    input_method_ash_->CommitText(
        test_case.committed_text,
        TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
    EXPECT_TRUE(
        input_method_ash_->SetComposingRange(0, test_case.range_end, {}));
    std::move(callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

    EXPECT_EQ(client.text(), test_case.expected_text);
    EXPECT_EQ(client.selection(), test_case.expected_selection);
    EXPECT_EQ(client.composition_range(), test_case.expected_composition_range);
    // Rejecting a deferred composing range resets the engine immediately,
    // leaving `composing_text_` false; applying it resets only when canceled.
    const bool rejected = test_case.expected_composition_range.is_empty();
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(),
              resets_before + (rejected ? 1 : 0));
    input_method_ash_->CancelComposition(&client);
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), resets_before + 1);
    input_method_ash_->SetFocusedTextInputClient(nullptr);
  }
}

TEST_F(InputMethodAshKeyEventTest,
       CommitTextThenSetComposingRangeReplacesSelection) {
  class InsertCharFakeTextInputClient : public FakeTextInputClient {
   public:
    InsertCharFakeTextInputClient()
        : FakeTextInputClient(ui::TEXT_INPUT_TYPE_TEXT) {}

    // ui::TextInputClient:
    void InsertChar(const ui::KeyEvent& event) override {
      InsertText(std::u16string(1, event.GetCharacter()),
                 InsertTextCursorBehavior::kMoveCursorAfterText);
    }
  };

  struct ReplaceSelectionCase {
    const char16_t* committed_text;
    uint32_t range_end;
    const char16_t* expected_text;
    gfx::Range expected_selection;
    gfx::Range expected_composition_range;
  };
  static constexpr ReplaceSelectionCase kCases[] = {
      // Single-character `CommitText()` (`InsertChar()` path) followed by a
      // post-commit `SetComposingRange()` replacing selection [0, 3].
      {u"x", 1, u"x def", gfx::Range(1, 1), gfx::Range(0, 1)},
      // Multi-character `CommitText()` (`InsertText()` path) followed by a
      // post-commit `SetComposingRange()` replacing selection [0, 3].
      {u"xy", 2, u"xy def", gfx::Range(2, 2), gfx::Range(0, 2)},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(UTF16ToUTF8(test_case.committed_text));
    const int resets_before = mock_ime_engine_handler_->reset_call_count();
    InsertCharFakeTextInputClient client;
    client.SetTextAndSelection(u"abc def", gfx::Range(0, 3));
    input_method_ash_->SetFocusedTextInputClient(&client);

    ui::KeyEvent key_event(
        ui::EventType::kKeyPressed, ui::VKEY_X, ui::DomCode::US_X, ui::EF_NONE,
        ui::DomKey::FromCharacter('x'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&key_event);
    KeyEventCallback callback =
        mock_ime_engine_handler_->last_passed_callback();
    input_method_ash_->CommitText(
        test_case.committed_text,
        TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
    EXPECT_TRUE(
        input_method_ash_->SetComposingRange(0, test_case.range_end, {}));
    std::move(callback).Run(ui::ime::KeyEventHandledState::kHandledByIME);

    EXPECT_EQ(client.text(), test_case.expected_text);
    EXPECT_EQ(client.selection(), test_case.expected_selection);
    EXPECT_EQ(client.composition_range(), test_case.expected_composition_range);
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), resets_before);
    input_method_ash_->CancelComposition(&client);
    EXPECT_EQ(mock_ime_engine_handler_->reset_call_count(), resets_before + 1);
    input_method_ash_->SetFocusedTextInputClient(nullptr);
  }
}

namespace {

class CallbackTextInputClient : public FakeTextInputClient {
 public:
  CallbackTextInputClient() : FakeTextInputClient(ui::TEXT_INPUT_TYPE_TEXT) {}

  void set_on_insert_char(base::RepeatingCallback<void(char16_t)> cb) {
    on_insert_char_ = std::move(cb);
  }
  void set_on_insert_text(
      base::RepeatingCallback<void(const std::u16string&)> cb) {
    on_insert_text_ = std::move(cb);
  }
  void set_on_set_composition_from_existing_text(base::RepeatingClosure cb) {
    on_set_composition_from_existing_text_ = std::move(cb);
  }
  void set_on_set_composition_text(base::RepeatingClosure cb) {
    on_set_composition_text_ = std::move(cb);
  }

  void InsertChar(const ui::KeyEvent& event) override {
    if (on_insert_char_) {
      on_insert_char_.Run(event.GetCharacter());
    }
  }
  void InsertText(const std::u16string& text,
                  InsertTextCursorBehavior cursor_behavior) override {
    if (on_insert_text_) {
      on_insert_text_.Run(text);
    }
  }
  bool SetCompositionFromExistingText(
      const gfx::Range& range,
      const std::vector<ui::ImeTextSpan>& ui_ime_text_spans) override {
    if (on_set_composition_from_existing_text_) {
      on_set_composition_from_existing_text_.Run();
      return true;
    }
    return FakeTextInputClient::SetCompositionFromExistingText(
        range, ui_ime_text_spans);
  }
  void SetCompositionText(const CompositionText& composition) override {
    if (on_set_composition_text_) {
      on_set_composition_text_.Run();
      return;
    }
    FakeTextInputClient::SetCompositionText(composition);
  }

 private:
  base::RepeatingCallback<void(char16_t)> on_insert_char_;
  base::RepeatingCallback<void(const std::u16string&)> on_insert_text_;
  base::RepeatingClosure on_set_composition_from_existing_text_;
  base::RepeatingClosure on_set_composition_text_;
};

}  // namespace

TEST_F(InputMethodAshKeyEventTest,
       PendingCommitInsertCharHandlesReentrantClientChange) {
  // Exceeds libc++ SSO capacity so `pending_commit_->text` is heap-allocated
  // and ASan catches a UAF if iterated in place.
  const std::u16string kCommitText = u"\x1b" + std::u16string(32, u'a');

  for (const bool destroy_client : {false, true}) {
    SCOPED_TRACE(destroy_client ? "destroy" : "detach_and_reattach");
    std::u16string received_chars;
    auto client = std::make_unique<CallbackTextInputClient>();
    bool did_reenter = false;
    client->set_on_insert_char(base::BindLambdaForTesting([&](char16_t ch) {
      received_chars.push_back(ch);
      if (did_reenter || ch != u'\x1b') {
        return;
      }
      did_reenter = true;
      input_method_ash_->DetachTextInputClient(client.get());
      if (destroy_client) {
        client.reset();
      } else {
        input_method_ash_->SetFocusedTextInputClient(client.get());
      }
    }));
    input_method_ash_->SetFocusedTextInputClient(client.get());

    // Hold a key in flight so CommitText() stays buffered in `pending_commit_`.
    ui::KeyEvent in_flight_key(
        ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A, ui::EF_NONE,
        ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&in_flight_key);
    KeyEventCallback held_callback =
        mock_ime_engine_handler_->last_passed_callback();
    input_method_ash_->CommitText(
        kCommitText,
        TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
    std::optional<bool> autocorrect_result;
    if (destroy_client) {
      // Queue pending autocorrect and composition state before switching to
      // NONE so we verify none of it leaks if InsertChar() destroys `client`.
      input_method_ash_->SetAutocorrectRange(
          gfx::Range(0, 1), base::BindOnce([](std::optional<bool>* out,
                                              bool result) { *out = result; },
                                           &autocorrect_result));
      input_method_ash_->UpdateCompositionText(CompositionText(), 0,
                                               /*visible=*/false);
    }

    // Transition to NONE so ResetContext() returns early, then send
    // Ctrl+Shift+U to flush `pending_commit_` via the InsertChar() loop.
    client->set_text_input_type(ui::TEXT_INPUT_TYPE_NONE);
    input_method_ash_->OnTextInputTypeChanged(client.get());
    ui::KeyEvent hex_start(
        ui::EventType::kKeyPressed, ui::VKEY_U, ui::DomCode::US_U,
        ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN, ui::DomKey::FromCharacter('U'),
        ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&hex_start);

    EXPECT_EQ(received_chars, destroy_client ? u"\x1b" : kCommitText);
    EXPECT_EQ(input_method_ash_->GetTextInputClient(), client.get());
    EXPECT_FALSE(input_method_ash_->HasInputMethodResult());
    if (destroy_client) {
      EXPECT_EQ(autocorrect_result, false);
    }
    input_method_ash_->SetFocusedTextInputClient(nullptr);
  }
}

TEST_F(InputMethodAshKeyEventTest,
       PendingCommitInsertTextStopsWhenClientDestroyedMidCommit) {
  std::vector<std::u16string> inserted_chunks;
  auto client = std::make_unique<CallbackTextInputClient>();
  client->set_on_insert_text(
      base::BindLambdaForTesting([&](const std::u16string& text) {
        inserted_chunks.push_back(text);
        input_method_ash_->DetachTextInputClient(client.get());
        client.reset();
      }));
  input_method_ash_->SetFocusedTextInputClient(client.get());

  ui::KeyEvent key_event(ui::EventType::kKeyPressed, ui::VKEY_A,
                         ui::DomCode::US_A, ui::EF_NONE,
                         ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
  input_method_ash_->DispatchKeyEvent(&key_event);
  input_method_ash_->CommitText(
      u"ab", TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  input_method_ash_->CommitText(
      u"cd", TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
  std::optional<bool> autocorrect_result;
  input_method_ash_->SetAutocorrectRange(
      gfx::Range(0, 2), base::BindOnce([](std::optional<bool>* out,
                                          bool result) { *out = result; },
                                       &autocorrect_result));

  std::move(mock_ime_engine_handler_->last_passed_callback())
      .Run(ui::ime::KeyEventHandledState::kHandledByIME);

  EXPECT_THAT(inserted_chunks, testing::ElementsAre(u"ab"));
  EXPECT_EQ(input_method_ash_->GetTextInputClient(), nullptr);
  EXPECT_FALSE(input_method_ash_->HasInputMethodResult());
  EXPECT_EQ(autocorrect_result, false);
}

TEST_F(InputMethodAshKeyEventTest,
       PendingCompositionHandlesClientDestroyedDuringFlush) {
  for (const bool destroy_in_range : {true, false}) {
    SCOPED_TRACE(destroy_in_range ? "set_composition_from_existing_text"
                                  : "set_composition_text");
    auto client = std::make_unique<CallbackTextInputClient>();
    client->SetTextAndSelection(u"abc", gfx::Range(3, 3));
    auto destroy_client = base::BindLambdaForTesting([&] {
      input_method_ash_->DetachTextInputClient(client.get());
      client.reset();
    });
    if (destroy_in_range) {
      client->set_on_set_composition_from_existing_text(destroy_client);
    } else {
      client->set_on_set_composition_text(destroy_client);
    }
    input_method_ash_->SetFocusedTextInputClient(client.get());

    ui::KeyEvent key_event(
        ui::EventType::kKeyPressed, ui::VKEY_A, ui::DomCode::US_A, ui::EF_NONE,
        ui::DomKey::FromCharacter('a'), ui::EventTimeForNow());
    input_method_ash_->DispatchKeyEvent(&key_event);
    if (destroy_in_range) {
      EXPECT_TRUE(input_method_ash_->SetComposingRange(0, 3, {}));
    }
    CompositionText comp;
    comp.text = u"hello";
    input_method_ash_->UpdateCompositionText(comp, comp.text.length(),
                                             /*visible=*/true);
    std::optional<bool> autocorrect_result;
    input_method_ash_->SetAutocorrectRange(
        gfx::Range(0, 3), base::BindOnce([](std::optional<bool>* out,
                                            bool result) { *out = result; },
                                         &autocorrect_result));

    std::move(mock_ime_engine_handler_->last_passed_callback())
        .Run(ui::ime::KeyEventHandledState::kHandledByIME);

    EXPECT_EQ(input_method_ash_->GetTextInputClient(), nullptr);
    EXPECT_FALSE(input_method_ash_->HasInputMethodResult());
    EXPECT_EQ(autocorrect_result, false);
  }
}

}  // namespace ash
