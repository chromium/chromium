// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/headless/test/headless_mode_browsertest.h"

#include "base/command_line.h"
#include "base/test/scoped_command_line.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/headless/headless_mode_init.h"
#include "chrome/browser/headless/test/headless_mode_browsertest_utils.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_switches.h"
#include "components/password_manager/core/browser/password_manager_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host_platform.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/platform_window/platform_window.h"
#include "ui/views/widget/widget.h"

namespace headless {

namespace test {

bool IsPlatformWindowVisible(views::Widget* widget) {
  CHECK(widget);

  gfx::NativeWindow native_window = widget->GetNativeWindow();
  CHECK(native_window);

  aura::WindowTreeHostPlatform* host =
      aura::WindowTreeHostPlatform::GetHostForWindow(native_window);
  CHECK(host);

  ui::PlatformWindow* platform_window = host->platform_window();
  CHECK(platform_window);

  return platform_window->IsVisible();
}

gfx::Rect GetPlatformWindowExpectedBounds(views::Widget* widget) {
  CHECK(widget);

  gfx::NativeWindow native_window = widget->GetNativeWindow();
  CHECK(native_window);

  aura::WindowTreeHostPlatform* host =
      aura::WindowTreeHostPlatform::GetHostForWindow(native_window);
  CHECK(host);

  ui::PlatformWindow* platform_window = host->platform_window();
  CHECK(platform_window);

  return platform_window->GetBoundsInPixels();
}

}  // namespace test

namespace {

ui::PlatformWindow* GetPlatformWindow(BrowserWindowInterface* browser) {
  DCHECK(browser);
  auto* window_tree_host_platform =
      aura::WindowTreeHostPlatform::GetHostForWindow(
          browser->GetWindow()->GetNativeWindow());
  return window_tree_host_platform->platform_window();
}

IN_PROC_BROWSER_TEST_F(HeadlessModeBrowserTest, OzonePlatformHeadless) {
  // On Linux, new headless Chrome uses Ozone/Headless.
  ASSERT_NE(ui::OzonePlatform::GetInstance(), nullptr);
  EXPECT_EQ(ui::OzonePlatform::GetPlatformNameForTest(), "headless");
}

IN_PROC_BROWSER_TEST_F(HeadlessModeBrowserTest, PlatformWindowCantCapture) {
  // Ozone/headless uses StubWindow which is the only PlatformWindow
  // implementation that does not recognize capture setting.
  ui::PlatformWindow* platform_window = GetPlatformWindow(browser());
  platform_window->SetCapture();
  EXPECT_FALSE(platform_window->HasCapture());
}

IN_PROC_BROWSER_TEST_F(HeadlessModeBrowserTest,
                       EphemeralUserDataDirUsesBasicPasswordStore) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::test::ScopedCommandLine scoped_command_line;
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->RemoveSwitch(::switches::kUserDataDir);
  command_line->RemoveSwitch(password_manager::kPasswordStore);

  auto handle_expected = headless::InitHeadlessMode();
  ASSERT_TRUE(handle_expected.has_value()) << handle_expected.error();
  EXPECT_EQ(command_line->GetSwitchValueASCII(password_manager::kPasswordStore),
            "basic");
}

IN_PROC_BROWSER_TEST_F(HeadlessModeBrowserTest,
                       ExplicitUserDataDirOrPasswordStorePreserved) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  {
    base::test::ScopedCommandLine scoped_command_line;
    base::CommandLine* command_line =
        scoped_command_line.GetProcessCommandLine();
    ASSERT_TRUE(command_line->HasSwitch(::switches::kUserDataDir));
    command_line->RemoveSwitch(password_manager::kPasswordStore);

    auto handle_expected = headless::InitHeadlessMode();
    ASSERT_TRUE(handle_expected.has_value()) << handle_expected.error();
    EXPECT_FALSE(command_line->HasSwitch(password_manager::kPasswordStore));
  }

  {
    base::test::ScopedCommandLine scoped_command_line;
    base::CommandLine* command_line =
        scoped_command_line.GetProcessCommandLine();
    command_line->RemoveSwitch(::switches::kUserDataDir);
    command_line->RemoveSwitch(password_manager::kPasswordStore);
    command_line->AppendSwitchASCII(password_manager::kPasswordStore,
                                    "gnome-libsecret");

    auto handle_expected = headless::InitHeadlessMode();
    ASSERT_TRUE(handle_expected.has_value()) << handle_expected.error();
    EXPECT_EQ(
        command_line->GetSwitchValueASCII(password_manager::kPasswordStore),
        "gnome-libsecret");
  }
}

INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    HeadlessModeBrowserTestWithStartWindowMode,
    testing::Values(kStartWindowNormal,
                    kStartWindowMaximized,
                    kStartWindowFullscreen),
    [](const testing::TestParamInfo<
        HeadlessModeBrowserTestWithStartWindowMode::ParamType>& info) {
      switch (info.param) {
        case kStartWindowNormal:
          return "Normal";
        case kStartWindowMaximized:
          return "Maximized";
        case kStartWindowFullscreen:
          return "Fullscreen";
      }
    });

IN_PROC_BROWSER_TEST_P(HeadlessModeBrowserTestWithStartWindowMode,
                       BrowserDesktopWindowVisibility) {
  // On Linux, new headless Chrome browser window exists and is visible.
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
}

}  // namespace

}  // namespace headless
