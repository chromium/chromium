// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/upgrade_notification_controller.h"

#include "base/i18n/time_formatting.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/critical_notification_bubble_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/test_support/app_menu_test_accessor.h"
#include "chrome/grit/branded_strings.h"
#include "content/public/test/browser_test.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/window/dialog_delegate.h"

class OutdatedUpgradeBubbleTest : public DialogBrowserTest {
 public:
  OutdatedUpgradeBubbleTest() = default;
  OutdatedUpgradeBubbleTest(const OutdatedUpgradeBubbleTest&) = delete;
  OutdatedUpgradeBubbleTest& operator=(const OutdatedUpgradeBubbleTest&) =
      delete;

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    auto* const upgrade_notification_controller =
        UpgradeNotificationController::From(browser());
    CHECK(upgrade_notification_controller);

    if (name == "Outdated") {
      upgrade_notification_controller->OnOutdatedInstall();
    } else if (name == "NoAutoUpdate") {
      upgrade_notification_controller->OnOutdatedInstallNoAutoUpdate();
    } else if (name == "Critical") {
      upgrade_notification_controller->OnCriticalUpgradeInstalled();
    } else {
      ADD_FAILURE();
    }
  }

  bool VerifyUi() override {
    AppMenuTestAccessor app_menu(browser());
    if (!base::test::RunUntil([&]() { return app_menu.IsHighlighted(); })) {
      return false;
    }
    return DialogBrowserTest::VerifyUi();
  }

  void DismissUi() override {
    DialogBrowserTest::DismissUi();
    AppMenuTestAccessor app_menu(browser());
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !app_menu.IsHighlighted(); }));
  }
};

IN_PROC_BROWSER_TEST_F(OutdatedUpgradeBubbleTest, InvokeUi_Outdated) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(OutdatedUpgradeBubbleTest, InvokeUi_NoAutoUpdate) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(OutdatedUpgradeBubbleTest,
                       OutdatedBubbleUsesLinuxCopyAndOkButton) {
  views::Widget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  views::Widget::Widgets before =
      views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView());

  ShowUi("Outdated");

  views::Widget* bubble_widget = nullptr;
  for (views::Widget* widget :
       views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView())) {
    if (!before.contains(widget) &&
        widget->widget_delegate()->AsDialogDelegate()) {
      bubble_widget = widget;
      break;
    }
  }
  ASSERT_TRUE(bubble_widget);
  views::DialogDelegate* dialog_delegate =
      bubble_widget->widget_delegate()->AsDialogDelegate();
  EXPECT_EQ(dialog_delegate->GetWindowTitle(),
            l10n_util::GetStringUTF16(IDS_UPGRADE_BUBBLE_MENU_ITEM));
  EXPECT_EQ(dialog_delegate->GetDialogButtonLabel(ui::mojom::DialogButton::kOk),
            l10n_util::GetStringUTF16(IDS_APP_OK));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  dialog_delegate->AcceptDialog();
  destroyed_waiter.Wait();
  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
}
#endif

// The critical upgrade dialog is intentionally only shown on Windows.
#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(OutdatedUpgradeBubbleTest, InvokeUi_Critical) {
  // Omit seconds so as to have a consistent string for pixel tests.
  CriticalNotificationBubbleView::ScopedSetTimeFormatterForTesting scoper(
      &base::TimeDurationFormat);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(OutdatedUpgradeBubbleTest,
                       CriticalNotificationBubbleViewAccessibleProperties) {
  auto* const upgrade_notification_controller =
      UpgradeNotificationController::From(browser());
  auto bubble_view = upgrade_notification_controller
                         ->GetCriticalNotificationBubbleViewForTest();
  ASSERT_TRUE(bubble_view);

  ui::AXNodeData data;
  bubble_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kAlertDialog);
}
#endif
