// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/editable_combobox/editable_password_combobox.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/mock_callback.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/input_method_observer.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/models/combobox_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/editable_combobox/editable_combobox.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#endif

namespace views {

using ::testing::Return;
using ::testing::StrictMock;

class EditablePasswordComboboxTest : public ViewsTestBase {
 public:
  static constexpr int kComboboxId = 123;

  EditablePasswordComboboxTest() = default;

  EditablePasswordComboboxTest(const EditablePasswordComboboxTest&) = delete;
  EditablePasswordComboboxTest& operator=(const EditablePasswordComboboxTest&) =
      delete;

  // Initializes the combobox and the widget containing it.
  void SetUp() override;

  void TearDown() override;

 protected:
  size_t GetItemCount() {
    return combobox()->GetMenuModelForTesting()->GetItemCount();
  }

  std::u16string GetItemAt(size_t index) {
    return combobox()->GetItemTextForTesting(index);
  }

  void SelectItem(size_t index) { combobox()->OnItemSelected(index); }

  ui::AXNodeData GetAccessibleNodeData() {
    ui::AXNodeData data;
    combobox()->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data;
  }

  void ExpectProtectedAccessibleValue(size_t expected_length) {
    const ui::AXNodeData data = GetAccessibleNodeData();
    EXPECT_TRUE(data.HasState(ax::mojom::State::kProtected));
    EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kValue),
              std::u16string(expected_length,
                             gfx::RenderText::kPasswordReplacementChar));
  }

  void ExpectUnprotectedAccessibleValue(std::u16string_view expected_value) {
    const ui::AXNodeData data = GetAccessibleNodeData();
    EXPECT_FALSE(data.HasState(ax::mojom::State::kProtected));
    EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kValue),
              expected_value);
  }

  // Clicks the eye button to reveal or obscure the password.
  void ClickEye() {
    ToggleImageButton* eye = combobox()->GetEyeButtonForTesting();
    generator_->MoveMouseTo(eye->GetBoundsInScreen().CenterPoint());
    generator_->ClickLeftButton();
  }

  EditablePasswordCombobox* combobox() {
    return static_cast<EditablePasswordCombobox*>(
        widget_->GetContentsView()->GetViewByID(kComboboxId));
  }

  Textfield& GetTextfield() { return combobox()->GetTextfield(); }

  Widget* widget() { return widget_.get(); }

  base::MockCallback<Button::PressedCallback::Callback>* eye_mock_callback() {
    return &eye_callback_;
  }

 private:
  std::unique_ptr<Widget> widget_;
  base::MockCallback<Button::PressedCallback::Callback> eye_callback_;

  // Used for simulating eye button clicks.
  std::unique_ptr<ui::test::EventGenerator> generator_;

#if BUILDFLAG(IS_MAC)
  MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations_;
#endif
};

// Initializes the combobox with the given items.
void EditablePasswordComboboxTest::SetUp() {
  ViewsTestBase::SetUp();

  auto combobox = std::make_unique<EditablePasswordCombobox>(
      std::make_unique<ui::SimpleComboboxModel>(
          std::vector<ui::SimpleComboboxModel::Item>{
              ui::SimpleComboboxModel::Item(u"item0"),
              ui::SimpleComboboxModel::Item(u"item1")}),
      style::CONTEXT_BUTTON, style::STYLE_PRIMARY, /* display_arrow=*/true,
      Button::PressedCallback(eye_callback_.Get()));
  // Set dummy tooltips and name to avoid running into a11y-related DCHECKs.
  combobox->SetPasswordIconTooltips(u"Show password", u"Hide password");
  combobox->GetViewAccessibility().SetName(u"Password field");
  combobox->SetID(kComboboxId);

  widget_ = std::make_unique<Widget>();
  Widget::InitParams params =
      CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                   Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.bounds = gfx::Rect(0, 0, 1000, 1000);
  combobox->SetBoundsRect(gfx::Rect(0, 0, 500, 40));

  widget_->Init(std::move(params));
  View* container = widget_->SetContentsView(std::make_unique<View>());
  container->AddChildView(std::move(combobox));

  generator_ =
      std::make_unique<ui::test::EventGenerator>(GetRootWindow(widget_.get()));

  widget_->Show();

#if BUILDFLAG(IS_MAC)
  // The event loop needs to be flushed here, otherwise in various tests:
  // 1. The actual showing of the native window backing the widget gets delayed
  //    until a spin of the event loop.
  // 2. The combobox menu object is triggered, and it starts listening for the
  //    "window did become key" notification as a sign that it lost focus and
  //    should close.
  // 3. The event loop is spun, and the actual showing of the native window
  //    triggers the close of the menu opened from within the window.
  base::RunLoop().RunUntilIdle();
#endif
}

void EditablePasswordComboboxTest::TearDown() {
  if (widget_) {
    if (EditablePasswordCombobox* box = combobox();
        box && box->menu_runner_ && box->menu_runner_->IsRunning()) {
      box->menu_runner_->Cancel();
      test::WaitForMenuClosureAnimation();
    }
  }
  generator_.reset();
  if (widget_) {
    widget_->Close();
  }
  ViewsTestBase::TearDown();
}

TEST_F(EditablePasswordComboboxTest, PasswordCanBeHiddenAndRevealed) {
  const std::u16string kObscuredPassword(
      5, gfx::RenderText::kPasswordReplacementChar);

  ASSERT_EQ(2u, GetItemCount());
  EXPECT_FALSE(combobox()->ArePasswordsRevealed());
  EXPECT_EQ(kObscuredPassword, GetItemAt(0));
  EXPECT_EQ(kObscuredPassword, GetItemAt(1));

  combobox()->RevealPasswords(/*revealed=*/true);
  EXPECT_TRUE(combobox()->ArePasswordsRevealed());
  EXPECT_EQ(u"item0", GetItemAt(0));
  EXPECT_EQ(u"item1", GetItemAt(1));
  EXPECT_TRUE(GetTextfield().GetTextInputFlags() &
              ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  gfx::Range range;
  EXPECT_FALSE(GetTextfield().GetTextRange(&range));

  combobox()->RevealPasswords(/*revealed=*/false);
  EXPECT_FALSE(combobox()->ArePasswordsRevealed());
  EXPECT_EQ(kObscuredPassword, GetItemAt(0));
  EXPECT_EQ(kObscuredPassword, GetItemAt(1));
  EXPECT_TRUE(GetTextfield().GetTextInputFlags() &
              ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  EXPECT_FALSE(GetTextfield().GetTextRange(&range));
}

TEST_F(EditablePasswordComboboxTest,
       RevealPasswordsPreservesPasswordFlagsDuringNotifications) {
  class PasswordNotificationObserver : public ui::InputMethodObserver {
   public:
    explicit PasswordNotificationObserver(const ui::TextInputClient& expected)
        : expected_(expected) {}

    void OnFocus() override {}
    void OnBlur() override {}
    void OnCaretBoundsChanged(const ui::TextInputClient* client) override {
      if (client == &expected_.get()) {
        VerifyProtected(client);
      }
    }
    void OnTextInputStateChanged(const ui::TextInputClient* client) override {
      if (client == &expected_.get()) {
        ++state_changes_;
        VerifyProtected(client);
      }
    }
    void OnInputMethodDestroyed(const ui::InputMethod* input_method) override {}

    int state_changes() const { return state_changes_; }

   private:
    void VerifyProtected(const ui::TextInputClient* client) {
      const bool is_password =
          client->GetTextInputType() == ui::TEXT_INPUT_TYPE_PASSWORD ||
          (client->GetTextInputFlags() & ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
      EXPECT_TRUE(is_password);
      gfx::Range range;
      EXPECT_FALSE(client->GetTextRange(&range));
    }

    const raw_ref<const ui::TextInputClient> expected_;
    int state_changes_ = 0;
  };

  GetTextfield().RequestFocus();
  GetTextfield().SetText(u"item0");

  ui::InputMethod* input_method = widget()->GetInputMethod();
  ASSERT_TRUE(input_method);
  PasswordNotificationObserver observer(GetTextfield());
  input_method->AddObserver(&observer);

  combobox()->RevealPasswords(/*revealed=*/true);
  combobox()->RevealPasswords(/*revealed=*/false);

  input_method->RemoveObserver(&observer);
  // Not all platform InputMethod implementations notify observers on
  // OnCaretBoundsChanged() in unit tests (e.g. Mac, Fuchsia, and Windows
  // without TSFBridge), though OnCaretBoundsChanged() is still checked above
  // whenever fired.
  EXPECT_GT(observer.state_changes(), 0);
}

TEST_F(EditablePasswordComboboxTest, EyeButtonClickInvokesCallback) {
  EXPECT_CALL(*eye_mock_callback(), Run);
  ClickEye();
}

TEST_F(EditablePasswordComboboxTest, NoCrashWithoutWidget) {
  auto combobox = std::make_unique<EditablePasswordCombobox>(
      std::make_unique<ui::SimpleComboboxModel>(
          std::vector<ui::SimpleComboboxModel::Item>{
              ui::SimpleComboboxModel::Item(u"item0"),
              ui::SimpleComboboxModel::Item(u"item1")}));
  // Showing the dropdown should silently fail.
  combobox->RevealPasswords(true);
}

TEST_F(EditablePasswordComboboxTest, AccessibleValueObscuredAndRevealed) {
  ExpectProtectedAccessibleValue(0);

  // `SetText()` masks the accessible value while obscured.
  combobox()->SetText(u"secret");
  ExpectProtectedAccessibleValue(6);

  // Clearing text empties the accessible value while remaining protected.
  combobox()->SetText(u"");
  ExpectProtectedAccessibleValue(0);

  // User-triggered text insertion masks the accessible value while obscured.
  GetTextfield().InsertOrReplaceText(u"typed");
  EXPECT_EQ(combobox()->GetText(), u"typed");
  ExpectProtectedAccessibleValue(5);

  // Revealing exposes the plaintext value and clears `kProtected`.
  combobox()->RevealPasswords(/*revealed=*/true);
  ExpectUnprotectedAccessibleValue(u"typed");

  // Hiding re-masks the accessible value and restores `kProtected`.
  combobox()->RevealPasswords(/*revealed=*/false);
  ExpectProtectedAccessibleValue(5);
}

TEST_F(EditablePasswordComboboxTest, AccessibleValueMaskedOnItemSelection) {
  SelectItem(0);
  EXPECT_EQ(combobox()->GetText(), u"item0");
  ExpectProtectedAccessibleValue(5);
}

TEST_F(EditablePasswordComboboxTest, AccessibleValueMaskedWhenDisabled) {
  combobox()->SetText(u"secret");
  combobox()->SetEnabled(false);
  ExpectProtectedAccessibleValue(6);

  combobox()->SetText(u"disabledpw");
  ExpectProtectedAccessibleValue(10);

  // Disabling an ancestor keeps the value masked and protected.
  combobox()->SetEnabled(true);
  combobox()->parent()->SetEnabled(false);
  combobox()->SetText(u"ancestor");
  ExpectProtectedAccessibleValue(8);
}

TEST_F(EditablePasswordComboboxTest,
       RevealAndHideWhileDisabledRestoresProtectedMask) {
  combobox()->SetText(u"secret");
  combobox()->RevealPasswords(/*revealed=*/true);
  ExpectUnprotectedAccessibleValue(u"secret");

  combobox()->SetEnabled(false);
  combobox()->RevealPasswords(/*revealed=*/false);
  ExpectProtectedAccessibleValue(6);
}

TEST_F(EditablePasswordComboboxTest, AccessibleValueMaskedWhenReadOnly) {
  GetTextfield().SetReadOnly(true);
  combobox()->SetText(u"readonly");
  ExpectProtectedAccessibleValue(8);
}

TEST_F(EditablePasswordComboboxTest,
       AccessibleValueWhileRevealedThenReObscured) {
  combobox()->RevealPasswords(/*revealed=*/true);
  combobox()->SetText(u"visible");
  ExpectUnprotectedAccessibleValue(u"visible");

  SelectItem(0);
  EXPECT_EQ(combobox()->GetText(), u"item0");
  ExpectUnprotectedAccessibleValue(u"item0");

  combobox()->RevealPasswords(/*revealed=*/false);
  ExpectProtectedAccessibleValue(5);
}

}  // namespace views
