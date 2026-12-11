// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"

#include <windows.h>

#include <dwmapi.h>
#include <stdint.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "content/public/browser/desktop_media_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/display.h"
#include "ui/display/test/test_screen.h"
#include "ui/gfx/geometry/rect.h"

namespace omnibox_everywhere {

namespace {

WindowId IdFor(HWND hwnd) {
  return WindowId(reinterpret_cast<uintptr_t>(hwnd));
}

class DesktopWindowServiceWinTest : public testing::Test {
 protected:
  void TearDown() override {
    // Owned windows were created after their owners, so destroy in reverse.
    for (auto it = hwnds_.rbegin(); it != hwnds_.rend(); ++it) {
      ::DestroyWindow(*it);
    }
  }

  // Creates and shows a top-level window, owned by `owner` if set.
  HWND CreateTestWindow(DWORD ex_style,
                        HWND owner = nullptr,
                        DWORD style = WS_OVERLAPPEDWINDOW) {
    HWND hwnd =
        ::CreateWindowExW(ex_style, L"STATIC", /*lpWindowName=*/nullptr, style,
                          100, 100, 300, 200, owner, nullptr, nullptr, nullptr);
    if (hwnd) {
      ::ShowWindow(hwnd, SW_SHOWNOACTIVATE);
      hwnds_.push_back(hwnd);
    }
    return hwnd;
  }

  void DestroyTestWindow(HWND hwnd) {
    ::DestroyWindow(hwnd);
    std::erase(hwnds_, hwnd);
  }

  DesktopWindowSnapshot GetSnapshot() {
    base::test::TestFuture<DesktopWindowSnapshot> future;
    service_.GetSnapshot(future.GetCallback());
    return future.Take();
  }

  std::optional<WindowInfo> FindListedWindow(HWND hwnd) {
    DesktopWindowSnapshot snapshot = GetSnapshot();
    for (WindowInfo& window : snapshot.windows) {
      if (window.id == IdFor(hwnd)) {
        return std::move(window);
      }
    }
    return std::nullopt;
  }

  base::expected<CurrentWindow, WindowUnavailable> GetCurrent(
      const WindowId& id) {
    base::test::TestFuture<base::expected<CurrentWindow, WindowUnavailable>>
        future;
    service_.GetCurrentWindow(id, future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  DesktopWindowService service_;
  std::vector<HWND> hwnds_;
};

TEST_F(DesktopWindowServiceWinTest, ListsAppWindow) {
  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  std::optional<WindowInfo> window = FindListedWindow(hwnd);
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->is_chrome);
  EXPECT_FALSE(window->title);
  EXPECT_FALSE(window->bounds.IsEmpty());
}

TEST_F(DesktopWindowServiceWinTest, SkipsToolWindow) {
  HWND hwnd = CreateTestWindow(WS_EX_TOOLWINDOW);
  ASSERT_TRUE(hwnd);
  EXPECT_FALSE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, ListsBorderlessWindow) {
  HWND hwnd = CreateTestWindow(0, /*owner=*/nullptr, WS_POPUP);
  ASSERT_TRUE(hwnd);
  EXPECT_TRUE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, ListsTranslucentLayeredWindow) {
  HWND hwnd = CreateTestWindow(WS_EX_LAYERED);
  ASSERT_TRUE(hwnd);
  ASSERT_TRUE(::SetLayeredWindowAttributes(hwnd, 0, 128, LWA_ALPHA));
  EXPECT_TRUE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, SkipsFullyTransparentWindow) {
  HWND hwnd = CreateTestWindow(WS_EX_LAYERED);
  ASSERT_TRUE(hwnd);
  ASSERT_TRUE(::SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA));
  EXPECT_FALSE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, SkipsCloakedWindow) {
  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  BOOL cloak = TRUE;
  ASSERT_TRUE(SUCCEEDED(
      ::DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak))));
  EXPECT_FALSE(FindListedWindow(hwnd));
  EXPECT_EQ(GetCurrent(IdFor(hwnd)),
            base::unexpected(WindowUnavailable::kNotVisible));
}

TEST_F(DesktopWindowServiceWinTest, SkipsClickThroughWindow) {
  HWND hwnd = CreateTestWindow(WS_EX_LAYERED | WS_EX_TRANSPARENT);
  ASSERT_TRUE(hwnd);
  ASSERT_TRUE(::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA));
  EXPECT_FALSE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, SkipsNoActivateWindow) {
  HWND hwnd = CreateTestWindow(WS_EX_NOACTIVATE);
  ASSERT_TRUE(hwnd);
  EXPECT_FALSE(FindListedWindow(hwnd));
}

TEST_F(DesktopWindowServiceWinTest, SkipsOwnedWindow) {
  HWND owner = CreateTestWindow(0);
  ASSERT_TRUE(owner);
  HWND owned = CreateTestWindow(0, owner);
  ASSERT_TRUE(owned);
  EXPECT_TRUE(FindListedWindow(owner));
  EXPECT_FALSE(FindListedWindow(owned));
}

TEST_F(DesktopWindowServiceWinTest, ListsOwnedWindowWithAppWindowStyle) {
  HWND owner = CreateTestWindow(0);
  ASSERT_TRUE(owner);
  HWND owned = CreateTestWindow(WS_EX_APPWINDOW, owner);
  ASSERT_TRUE(owned);
  EXPECT_TRUE(FindListedWindow(owned));
}

TEST_F(DesktopWindowServiceWinTest, GetCurrentWindow) {
  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  std::optional<WindowInfo> window = FindListedWindow(hwnd);
  ASSERT_TRUE(window);

  base::expected<CurrentWindow, WindowUnavailable> current =
      GetCurrent(window->id);
  ASSERT_TRUE(current.has_value());
  EXPECT_EQ(current->media_id,
            content::DesktopMediaID(
                content::DesktopMediaID::TYPE_WINDOW,
                reinterpret_cast<content::DesktopMediaID::Id>(hwnd)));
  EXPECT_FALSE(current->bounds.IsEmpty());

  ::ShowWindow(hwnd, SW_HIDE);
  EXPECT_EQ(GetCurrent(window->id),
            base::unexpected(WindowUnavailable::kNotVisible));

  DestroyTestWindow(hwnd);
  EXPECT_EQ(GetCurrent(window->id),
            base::unexpected(WindowUnavailable::kClosed));
}

TEST_F(DesktopWindowServiceWinTest, ListsWindowsFrontToBack) {
  HWND first = CreateTestWindow(0);
  ASSERT_TRUE(first);
  HWND second = CreateTestWindow(0);
  ASSERT_TRUE(second);
  constexpr UINT kFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;

  // Returns true if `front` comes before `back` in a new snapshot.
  auto is_listed_before = [&](HWND front, HWND back) {
    DesktopWindowSnapshot snapshot = GetSnapshot();
    auto front_it =
        std::ranges::find(snapshot.windows, IdFor(front), &WindowInfo::id);
    auto back_it =
        std::ranges::find(snapshot.windows, IdFor(back), &WindowInfo::id);
    return front_it != snapshot.windows.end() &&
           back_it != snapshot.windows.end() && front_it < back_it;
  };

  // Puts the first window right behind the second one.
  ::SetWindowPos(first, second, 0, 0, 0, 0, kFlags);
  EXPECT_TRUE(is_listed_before(second, first));

  ::SetWindowPos(second, first, 0, 0, 0, 0, kFlags);
  EXPECT_TRUE(is_listed_before(first, second));
}

TEST_F(DesktopWindowServiceWinTest, ConvertsBoundsToDipsAndSetsDisplay) {
  display::test::TestScreen screen(/*create_display=*/true,
                                   /*register_screen=*/true);
  display::Display display = screen.GetPrimaryDisplay();
  display.set_device_scale_factor(2.0f);
  screen.display_list().UpdateDisplay(display);

  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  RECT native_rect;
  ASSERT_TRUE(::GetWindowRect(hwnd, &native_rect));
  const gfx::Rect expected_bounds =
      gfx::ScaleToEnclosingRect(gfx::Rect(native_rect), 0.5f);

  std::optional<WindowInfo> window = FindListedWindow(hwnd);
  ASSERT_TRUE(window);
  EXPECT_EQ(window->bounds, expected_bounds);
  EXPECT_EQ(window->display_id, display.id());

  base::expected<CurrentWindow, WindowUnavailable> current =
      GetCurrent(window->id);
  ASSERT_TRUE(current.has_value());
  EXPECT_EQ(current->bounds, expected_bounds);
  EXPECT_EQ(current->display_id, display.id());
}

TEST_F(DesktopWindowServiceWinTest, FitsMaximizedWindowToWorkArea) {
  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  ::ShowWindow(hwnd, SW_SHOWMAXIMIZED);
  MONITORINFO monitor_info = {.cbSize = sizeof(monitor_info)};
  ASSERT_TRUE(::GetMonitorInfo(
      ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor_info));

  // Without a `display::Screen`, bounds stay in screen pixels.
  std::optional<WindowInfo> window = FindListedWindow(hwnd);
  ASSERT_TRUE(window);
  EXPECT_EQ(window->bounds, gfx::Rect(monitor_info.rcWork));
}

TEST_F(DesktopWindowServiceWinTest, GetCurrentWindowSkipsNonAppWindows) {
  HWND owner = CreateTestWindow(0);
  ASSERT_TRUE(owner);
  HWND owned = CreateTestWindow(0, owner);
  ASSERT_TRUE(owned);
  HWND no_activate = CreateTestWindow(WS_EX_NOACTIVATE);
  ASSERT_TRUE(no_activate);

  EXPECT_EQ(GetCurrent(IdFor(owned)),
            base::unexpected(WindowUnavailable::kNotVisible));
  EXPECT_EQ(GetCurrent(IdFor(no_activate)),
            base::unexpected(WindowUnavailable::kNotVisible));
}

TEST_F(DesktopWindowServiceWinTest, GetCurrentWindowSkipsMinimizedWindow) {
  HWND hwnd = CreateTestWindow(0);
  ASSERT_TRUE(hwnd);
  ::ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
  EXPECT_EQ(GetCurrent(IdFor(hwnd)),
            base::unexpected(WindowUnavailable::kNotVisible));
}

}  // namespace

}  // namespace omnibox_everywhere
