// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/remote_actor_manual_entry_dialog_view.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using DialogOutcome =
    password_manager::RemoteActorManualEntryDialogController::DialogOutcome;

ui::MouseEvent CreateClickEvent() {
  return ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                        gfx::Point(), base::TimeTicks(),
                        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
}

class RemoteActorManualEntryDialogViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_widget_->Show();
  }

  void TearDown() override {
    dialog_.reset();
    anchor_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  RemoteActorManualEntryDialogView::Params MakeParams(
      std::optional<bool> default_save_to_gpm = true,
      std::u16string account_email = u"camille.c.walsh@gmail.com") {
    RemoteActorManualEntryDialogView::Params params;
    params.target_origin =
        url::Origin::Create(GURL("https://instacart.com/login"));
    params.account_email = std::move(account_email);
    params.default_save_to_gpm = default_save_to_gpm;
    return params;
  }

  void ShowDialog(RemoteActorManualEntryDialogView::Params params,
                  RemoteActorManualEntryDialogView::ResultCallback callback) {
    dialog_ = std::make_unique<RemoteActorManualEntryDialogView>(
        /*web_contents=*/nullptr, std::move(params), std::move(callback));
    dialog_->SetOwnershipOfNewWidget(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    std::unique_ptr<views::Widget> widget =
        base::WrapUnique(views::DialogDelegate::CreateDialogWidget(
            dialog_.get(), GetContext(), anchor_widget_->GetNativeView()));
    widget->Show();
    dialog_->AttachWidgetForTesting(std::move(widget));
  }

 protected:
  std::unique_ptr<views::Widget> anchor_widget_;
  std::unique_ptr<RemoteActorManualEntryDialogView> dialog_;
};

TEST_F(RemoteActorManualEntryDialogViewTest, InitialStateAndAccessibility) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(), result_future.GetCallback());

  ASSERT_NE(dialog_, nullptr);
  EXPECT_FALSE(dialog_->ShouldAllowKeyEventsDuringInputProtection());
  EXPECT_EQ(dialog_->GetInitiallyFocusedView(),
            dialog_->username_textfield_for_testing());
  EXPECT_EQ(dialog_->site_domain_label_for_testing()->GetText(),
            u"instacart.com");
  EXPECT_EQ(dialog_->GetAccessibleWindowTitle(),
            l10n_util::GetStringFUTF16(
                IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_ACCESSIBLE_TITLE,
                u"instacart.com"));
  EXPECT_EQ(dialog_->footer_label_for_testing()->GetText(),
            l10n_util::GetStringFUTF16(
                IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL,
                u"camille.c.walsh@gmail.com"));
  EXPECT_TRUE(dialog_->username_textfield_for_testing()->GetText().empty());
  EXPECT_TRUE(dialog_->password_textfield_for_testing()->GetText().empty());
  EXPECT_TRUE(dialog_->save_to_gpm_toggle_for_testing()->GetIsOn());
  EXPECT_FALSE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       ContinueButtonRequiresNonEmptyPassword) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(), result_future.GetCallback());

  dialog_->username_textfield_for_testing()->SetText(u"alexpark@gmail.com");
  EXPECT_FALSE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  dialog_->password_textfield_for_testing()->SetText(u"s3cret!");
  EXPECT_TRUE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  dialog_->password_textfield_for_testing()->SetText(u"");
  EXPECT_FALSE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       MaskedPasswordIsProtectedInAccessibilityTree) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(), result_future.GetCallback());

  dialog_->password_textfield_for_testing()->SetText(u"s3cret!");

  ui::AXNodeData password_ax;
  dialog_->password_textfield_for_testing()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&password_ax);
  EXPECT_TRUE(password_ax.HasState(ax::mojom::State::kProtected));
  EXPECT_NE(password_ax.GetStringAttribute(ax::mojom::StringAttribute::kValue),
            "s3cret!");

  ui::AXNodeData container_ax;
  dialog_->password_textfield_for_testing()
      ->parent()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&container_ax);
  EXPECT_NE(container_ax.GetStringAttribute(ax::mojom::StringAttribute::kValue),
            "s3cret!");
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       RevealButtonTogglesPasswordInputTypeAndProtection) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(), result_future.GetCallback());

  dialog_->password_textfield_for_testing()->SetText(u"s3cret!");
  EXPECT_EQ(dialog_->password_textfield_for_testing()->GetTextInputType(),
            ui::TEXT_INPUT_TYPE_PASSWORD);

  const ui::MouseEvent click = CreateClickEvent();
  views::test::ButtonTestApi(dialog_->reveal_password_button_for_testing())
      .NotifyClick(click);
  EXPECT_TRUE(dialog_->reveal_password_button_for_testing()->GetToggled());
  EXPECT_EQ(dialog_->password_textfield_for_testing()->GetTextInputType(),
            ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_TRUE(dialog_->password_textfield_for_testing()->GetTextInputFlags() &
              ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);

  views::test::ButtonTestApi(dialog_->reveal_password_button_for_testing())
      .NotifyClick(click);
  EXPECT_FALSE(dialog_->reveal_password_button_for_testing()->GetToggled());
  EXPECT_EQ(dialog_->password_textfield_for_testing()->GetTextInputType(),
            ui::TEXT_INPUT_TYPE_PASSWORD);
  EXPECT_TRUE(dialog_->password_textfield_for_testing()->GetTextInputFlags() &
              ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);

  ui::AXNodeData remasked_ax;
  dialog_->password_textfield_for_testing()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&remasked_ax);
  EXPECT_TRUE(remasked_ax.HasState(ax::mojom::State::kProtected));
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       EmptyAccountEmailUsesGenericFooterLabel) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/false, /*account_email=*/u""),
             result_future.GetCallback());

  EXPECT_EQ(
      dialog_->footer_label_for_testing()->GetText(),
      l10n_util::GetStringUTF16(
          IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL_NO_EMAIL));
  EXPECT_FALSE(dialog_->save_to_gpm_toggle_for_testing()->GetIsOn());
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       AcceptReturnsEnteredCredentialsAndToggledSaveState) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/false),
             result_future.GetCallback());

  dialog_->username_textfield_for_testing()->SetText(u"alexpark@gmail.com");
  dialog_->password_textfield_for_testing()->SetText(u"my-password");
  views::test::ButtonTestApi(dialog_->save_to_gpm_toggle_for_testing())
      .NotifyClick(CreateClickEvent());
  EXPECT_TRUE(dialog_->save_to_gpm_toggle_for_testing()->GetIsOn());

  dialog_->AcceptDialog();
  const DialogOutcome& result = result_future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->username, u"alexpark@gmail.com");
  EXPECT_EQ(result->password, password_manager::PasswordString(u"my-password"));
  EXPECT_TRUE(result->save_to_gpm);
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       OverlengthUsernameMarksInvalidAndDisablesContinue) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/false),
             result_future.GetCallback());

  dialog_->username_textfield_for_testing()->SetText(std::u16string(
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength + 1, u'u'));
  dialog_->password_textfield_for_testing()->SetText(std::u16string(
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength, u'p'));

  EXPECT_TRUE(dialog_->username_textfield_for_testing()->GetInvalid());
  EXPECT_FALSE(dialog_->password_textfield_for_testing()->GetInvalid());
  EXPECT_FALSE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_FALSE(dialog_->Accept());
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       OverlengthPasswordMarksInvalidAndDisablesContinue) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/false),
             result_future.GetCallback());

  dialog_->password_textfield_for_testing()->SetText(std::u16string(
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength + 1, u'p'));

  EXPECT_FALSE(dialog_->username_textfield_for_testing()->GetInvalid());
  EXPECT_TRUE(dialog_->password_textfield_for_testing()->GetInvalid());
  EXPECT_FALSE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_FALSE(dialog_->Accept());
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       AllowsPasswordOnlySubmitAtMaxLength) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/false),
             result_future.GetCallback());

  dialog_->password_textfield_for_testing()->SetText(std::u16string(
      password_manager::kMaxSaveAgentPasswordCredentialFieldLength, u'p'));
  EXPECT_FALSE(dialog_->password_textfield_for_testing()->GetInvalid());
  EXPECT_TRUE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  dialog_->AcceptDialog();
  const DialogOutcome& result = result_future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->username.empty());
  EXPECT_EQ(result->password.size(),
            password_manager::kMaxSaveAgentPasswordCredentialFieldLength);
}

TEST_F(RemoteActorManualEntryDialogViewTest, CancelReturnsCancelled) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(), result_future.GetCallback());

  dialog_->CancelDialog();
  ASSERT_FALSE(result_future.Get().has_value());
  EXPECT_EQ(
      result_future.Get().error(),
      password_manager::RemoteActorManualEntryDialogDismissReason::kCancelled);
}

TEST_F(RemoteActorManualEntryDialogViewTest,
       HiddenSaveToGpmOmitsFootnoteAndSubmitsFalse) {
  base::test::TestFuture<DialogOutcome> result_future;
  ShowDialog(MakeParams(/*default_save_to_gpm=*/std::nullopt),
             result_future.GetCallback());

  EXPECT_EQ(dialog_->footer_label_for_testing(), nullptr);
  EXPECT_EQ(dialog_->save_to_gpm_toggle_for_testing(), nullptr);
  EXPECT_EQ(dialog_->GetFootnoteViewForTesting(), nullptr);

  dialog_->username_textfield_for_testing()->SetText(u"alexpark@gmail.com");
  dialog_->password_textfield_for_testing()->SetText(u"my-password");
  EXPECT_TRUE(dialog_->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  dialog_->AcceptDialog();
  const DialogOutcome& result = result_future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->username, u"alexpark@gmail.com");
  EXPECT_EQ(result->password, password_manager::PasswordString(u"my-password"));
  EXPECT_FALSE(result->save_to_gpm);
}

}  // namespace
