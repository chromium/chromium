// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_connection_dialog.h"

#include <string>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace {

// Returns true if `view` or one of its descendants is a label with `text`.
bool HasLabelWithText(views::View* view, const std::u16string& text) {
  if (auto* label = views::AsViewClass<views::Label>(view);
      label && label->GetText() == text) {
    return true;
  }
  if (auto* styled_label = views::AsViewClass<views::StyledLabel>(view);
      styled_label && styled_label->GetText() == text) {
    return true;
  }
  for (views::View* child : view->children()) {
    if (HasLabelWithText(child, text)) {
      return true;
    }
  }
  return false;
}

// Shows the dialog and returns true if it contains a label with the string
// `message_id`. Closes the dialog before it returns.
bool DialogShowsMessage(BrowserWindowInterface* browser, int message_id) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;
  auto* dialog = DevToolsConnectionDialog::Show(browser, future.GetCallback());
  views::Widget* widget = dialog->GetDialogWidgetForTesting().get();
  if (!widget) {
    return false;
  }
  const bool result = HasLabelWithText(widget->GetRootView(),
                                       l10n_util::GetStringUTF16(message_id));
  widget->Close();
  EXPECT_TRUE(future.Wait());
  return result;
}

}  // namespace

class DevToolsConnectionDialogBrowserTest : public InProcessBrowserTest {};

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest,
                       MentionsReconnectionsByDefault) {
  EXPECT_TRUE(DialogShowsMessage(
      browser(),
      IDS_DEV_TOOLS_CONNECTION_DIALOG_MESSAGE_PART_1_WITH_RECONNECTIONS));
}

class DevToolsConnectionDialogAuthTokensDisabledBrowserTest
    : public InProcessBrowserTest {
 public:
  DevToolsConnectionDialogAuthTokensDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        features::kDevToolsRemoteDebuggingAuthTokens);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogAuthTokensDisabledBrowserTest,
                       DoesNotMentionReconnections) {
  EXPECT_TRUE(DialogShowsMessage(
      browser(), IDS_DEV_TOOLS_CONNECTION_DIALOG_MESSAGE_PART_1));
}

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest, NullBrowser) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;
  DevToolsConnectionDialog::Show(nullptr, future.GetCallback());
  EXPECT_EQ(future.Get(),
            content::DevToolsManagerDelegate::AcceptConnectionResult::kDeny);
}

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest, Accept) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;
  auto* dialog =
      DevToolsConnectionDialog::Show(browser(), future.GetCallback());
  views::Widget* widget = dialog->GetDialogWidgetForTesting().get();
  ASSERT_TRUE(widget);

  views::DialogDelegate* dialog_delegate =
      widget->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);

  dialog_delegate->AcceptDialog();

  EXPECT_EQ(future.Get(),
            content::DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
}

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest, Cancel) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;
  auto* dialog =
      DevToolsConnectionDialog::Show(browser(), future.GetCallback());
  views::Widget* widget = dialog->GetDialogWidgetForTesting().get();
  ASSERT_TRUE(widget);

  views::DialogDelegate* dialog_delegate =
      widget->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);

  dialog_delegate->CancelDialog();

  EXPECT_EQ(future.Get(),
            content::DevToolsManagerDelegate::AcceptConnectionResult::kDeny);
}

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest, Close) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;
  auto* dialog =
      DevToolsConnectionDialog::Show(browser(), future.GetCallback());
  views::Widget* widget = dialog->GetDialogWidgetForTesting().get();
  ASSERT_TRUE(widget);

  widget->Close();

  EXPECT_EQ(future.Get(),
            content::DevToolsManagerDelegate::AcceptConnectionResult::kDeny);
}

IN_PROC_BROWSER_TEST_F(DevToolsConnectionDialogBrowserTest, Disable) {
  base::test::TestFuture<
      content::DevToolsManagerDelegate::AcceptConnectionResult>
      future;

  auto* dialog =
      DevToolsConnectionDialog::Show(browser(), future.GetCallback());
  auto* widget = dialog->GetDialogWidgetForTesting().get();
  ASSERT_TRUE(widget);

  views::BubbleDialogModelHost* dialog_model_dialog =
      static_cast<views::BubbleDialogModelHost*>(widget->widget_delegate());
  ASSERT_TRUE(dialog_model_dialog);

  content::WebContentsAddedObserver new_tab_observer;

  // The click timestamp must be past the dialog's input protection window,
  // otherwise the extra button ignores it as a possibly unintended
  // interaction.
  views::test::ButtonTestApi(
      static_cast<views::MdTextButton*>(dialog_model_dialog->GetExtraView()))
      .NotifyClick(ui::MouseEvent(
          ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
          ui::EventTimeForNow() + 2 * views::GetDoubleClickInterval(),
          ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_EQ(future.Get(),
            content::DevToolsManagerDelegate::AcceptConnectionResult::kDeny);

  content::WebContents* new_web_contents = new_tab_observer.GetWebContents();
  content::TestNavigationObserver(new_web_contents).Wait();
  EXPECT_EQ(new_web_contents->GetVisibleURL(),
            "chrome://inspect/#remote-debugging");
}
