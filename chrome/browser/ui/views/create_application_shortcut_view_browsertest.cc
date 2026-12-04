// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/create_application_shortcut_view.h"

#include <optional>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "components/constrained_window/constrained_window_views.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/controls/button/checkbox.h"

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"
#endif

class CreateAppShortcutDialogTest : public DialogBrowserTest,
                                    public testing::WithParamInterface<bool> {
 public:
  CreateAppShortcutDialogTest() = default;
  CreateAppShortcutDialogTest(const CreateAppShortcutDialogTest&) = delete;
  CreateAppShortcutDialogTest& operator=(const CreateAppShortcutDialogTest&) =
      delete;

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
#if BUILDFLAG(IS_LINUX)
    desktop_shortcut_supported_.emplace(
        web_app::SetDesktopShortcutSupportedForTesting(name != "no_desktop"));
#endif
    ShowDialog();
  }

 protected:
  CreateChromeApplicationShortcutView* ShowDialog() {
    auto* view = new CreateChromeApplicationShortcutView(
        browser()->GetProfile(), /*is_extension=*/GetParam(),
        base::DoNothing());
    constrained_window::CreateBrowserModalDialogViews(
        view, browser()->GetWindow()->GetNativeWindow())
        ->Show();
    return view;
  }

  static views::Checkbox* desktop_check_box(
      CreateChromeApplicationShortcutView* view) {
    return view->desktop_check_box_;
  }

#if BUILDFLAG(IS_LINUX)
  std::optional<base::AutoReset<std::optional<bool>>>
      desktop_shortcut_supported_;
#endif
};

IN_PROC_BROWSER_TEST_P(CreateAppShortcutDialogTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_P(CreateAppShortcutDialogTest, InvokeUi_no_desktop) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(CreateAppShortcutDialogTest,
                       HidesDesktopOptionIfUnsupported) {
  auto supported = web_app::SetDesktopShortcutSupportedForTesting(false);
  CreateChromeApplicationShortcutView* view = ShowDialog();
  EXPECT_FALSE(desktop_check_box(view)->GetVisible());
}
#endif  // BUILDFLAG(IS_LINUX)

INSTANTIATE_TEST_SUITE_P(All, CreateAppShortcutDialogTest, ::testing::Bool());
