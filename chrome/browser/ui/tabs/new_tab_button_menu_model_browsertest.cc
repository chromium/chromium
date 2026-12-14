// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/new_tab_button_menu_model.h"

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"

namespace {

using NewTabButtonMenuModelBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(NewTabButtonMenuModelBrowserTest,
                       GetAcceleratorForCommandId) {
  NewTabButtonMenuModel model(browser());
  ui::Accelerator accelerator;

  EXPECT_FALSE(model.GetAcceleratorForCommandId(-1, &accelerator));

  BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser());
  ASSERT_TRUE(browser_window);
  ui::AcceleratorProvider* const provider =
      browser_window->GetAcceleratorProvider();
  ASSERT_TRUE(provider);

  ui::Accelerator expected_accelerator;
  ASSERT_TRUE(
      provider->GetAcceleratorForCommandId(IDC_NEW_TAB, &expected_accelerator));
  EXPECT_TRUE(model.GetAcceleratorForCommandId(IDC_NEW_TAB, &accelerator));
  EXPECT_EQ(expected_accelerator, accelerator);
}

}  // namespace
