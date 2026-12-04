// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bluetooth_device_credentials_view.h"

#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ui/bluetooth/bluetooth_dialogs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "components/constrained_window/constrained_window_views.h"
#include "content/public/browser/bluetooth_delegate.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if PAIR_BLUETOOTH_ON_DEMAND()

namespace {

constexpr char16_t kDeviceIdentifier[] = u"test-device";

}  // namespace

class BluetoothDeviceCredentialsViewBrowserTest : public DialogBrowserTest {
 public:
  BluetoothDeviceCredentialsViewBrowserTest() = default;
  ~BluetoothDeviceCredentialsViewBrowserTest() override = default;

  void ShowUi(const std::string& name) override {
    ShowBluetoothDeviceCredentialsDialog(
        browser()->GetTabStripModel()->GetActiveWebContents(),
        kDeviceIdentifier, base::NullCallback());
  }

 private:
  base::WeakPtrFactory<BluetoothDeviceCredentialsViewBrowserTest> weak_factory_{
      this};
};

IN_PROC_BROWSER_TEST_F(BluetoothDeviceCredentialsViewBrowserTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BluetoothDeviceCredentialsViewBrowserTest,
                       KeyEventsBlockedDuringInputProtection) {
  base::test::TestFuture<content::BluetoothDelegate::PairPromptResult> future;
  auto* view = new BluetoothDeviceCredentialsView(
      kDeviceIdentifier,
      future
          .GetCallback<const content::BluetoothDelegate::PairPromptResult&>());
  views::Widget* dialog_widget = constrained_window::ShowWebModalDialogViews(
      view, browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_NE(dialog_widget, nullptr);

  auto* passkey_text =
      views::AsViewClass<views::Textfield>(view->GetInitiallyFocusedView());
  ASSERT_NE(passkey_text, nullptr);
  passkey_text->InsertOrReplaceText(u"123456");

  views::MdTextButton* ok_button = view->GetOkButton();
  ASSERT_NE(ok_button, nullptr);

  const base::TimeTicks now = ui::EventTimeForNow();

  // Key events immediately after showing the dialog must be ignored.
  views::test::ButtonTestApi(ok_button).NotifyClick(ui::KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE, now));
  EXPECT_FALSE(dialog_widget->IsClosed());
  EXPECT_FALSE(future.IsReady());

  // Key events after the cooldown interval accept the dialog.
  views::test::ButtonTestApi(ok_button).NotifyClick(ui::KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE,
      now + views::GetDoubleClickInterval() + base::Milliseconds(1)));
  EXPECT_TRUE(dialog_widget->IsClosed());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(content::BluetoothDelegate::PairPromptStatus::kSuccess,
            future.Get().result_code);
  EXPECT_EQ("123456", future.Get().pin);
}

#endif  // PAIR_BLUETOOTH_ON_DEMAND()
