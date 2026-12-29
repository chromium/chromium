// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/native_menu_win.h"

#include <windows.h>

#include <memory>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/menus/simple_menu_model.h"

namespace views {

namespace {

class ScopedTestHwnd {
 public:
  ScopedTestHwnd()
      : hwnd_(::CreateWindowExW(0,
                                L"STATIC",
                                L"",
                                WS_OVERLAPPEDWINDOW,
                                0,
                                0,
                                100,
                                100,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr)) {}
  ScopedTestHwnd(const ScopedTestHwnd&) = delete;
  ScopedTestHwnd& operator=(const ScopedTestHwnd&) = delete;
  ~ScopedTestHwnd() { Destroy(); }

  HWND hwnd() const { return hwnd_; }

  void Destroy() {
    if (hwnd_ && ::IsWindow(hwnd_)) {
      ::DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
  }

 private:
  HWND hwnd_ = nullptr;
};

}  // namespace

class NativeMenuWinTest : public testing::Test {
 protected:
  static HMENU GetMenuHandle(const NativeMenuWin& menu) { return menu.menu_; }
};

TEST_F(NativeMenuWinTest, SystemMenuSubmenuOmitsNotifyByPos) {
  ScopedTestHwnd window;
  ASSERT_NE(nullptr, window.hwnd());

  ui::SimpleMenuModel submenu_model(nullptr);
  submenu_model.AddItem(101, u"Child");
  ui::SimpleMenuModel root_model(nullptr);
  root_model.AddSubMenu(100, u"Parent", &submenu_model);

  NativeMenuWin native_menu(&root_model, window.hwnd());
  native_menu.Rebuild(nullptr);

  HMENU sys_hmenu = GetMenuHandle(native_menu);
  ASSERT_NE(nullptr, sys_hmenu);
  HMENU sub_hmenu = ::GetSubMenu(sys_hmenu, 0);
  ASSERT_NE(nullptr, sub_hmenu);

  MENUINFO mi = {0};
  mi.cbSize = sizeof(mi);
  mi.fMask = MIM_STYLE;
  ASSERT_TRUE(::GetMenuInfo(sub_hmenu, &mi));
  EXPECT_FALSE(mi.dwStyle & MNS_NOTIFYBYPOS);
}

TEST_F(NativeMenuWinTest, SystemMenuDestructionResetsNativeSystemMenu) {
  ScopedTestHwnd window;
  ASSERT_NE(nullptr, window.hwnd());

  const int original_count =
      ::GetMenuItemCount(::GetSystemMenu(window.hwnd(), FALSE));
  ASSERT_GT(original_count, 0);

  ui::SimpleMenuModel submenu_model(nullptr);
  submenu_model.AddItem(101, u"Child");
  ui::SimpleMenuModel root_model(nullptr);
  root_model.AddSubMenu(100, u"Parent", &submenu_model);

  HMENU sub_hmenu = nullptr;
  {
    NativeMenuWin native_menu(&root_model, window.hwnd());
    native_menu.Rebuild(nullptr);
    EXPECT_EQ(::GetMenuItemCount(::GetSystemMenu(window.hwnd(), FALSE)),
              original_count + 1);
    sub_hmenu = ::GetSubMenu(GetMenuHandle(native_menu), 0);
    ASSERT_NE(nullptr, sub_hmenu);
    ASSERT_TRUE(::IsMenu(sub_hmenu));
  }

  // Destruction resets the system menu item count and destroys attached
  // submenus, and a subsequent Rebuild() re-populates the system menu cleanly.
  HMENU post_destroy_hmenu = ::GetSystemMenu(window.hwnd(), FALSE);
  ASSERT_NE(nullptr, post_destroy_hmenu);
  EXPECT_EQ(::GetMenuItemCount(post_destroy_hmenu), original_count);
  EXPECT_FALSE(::IsMenu(sub_hmenu));

  NativeMenuWin rebuilt_menu(&root_model, window.hwnd());
  rebuilt_menu.Rebuild(nullptr);
  EXPECT_EQ(GetMenuHandle(rebuilt_menu), post_destroy_hmenu);
  EXPECT_EQ(::GetMenuItemCount(post_destroy_hmenu), original_count + 1);
}

TEST_F(NativeMenuWinTest, RebuildAfterWindowDestroyedLeavesMenuNull) {
  ScopedTestHwnd window;
  ASSERT_NE(nullptr, window.hwnd());

  ui::SimpleMenuModel root_model(nullptr);
  root_model.AddItem(100, u"Item");

  NativeMenuWin native_menu(&root_model, window.hwnd());
  native_menu.Rebuild(nullptr);
  ASSERT_NE(nullptr, GetMenuHandle(native_menu));

  window.Destroy();
  native_menu.Rebuild(nullptr);
  EXPECT_EQ(nullptr, GetMenuHandle(native_menu));
  native_menu.UpdateStates();
}

TEST_F(NativeMenuWinTest, UpdateStatesAfterModelDestroyedIsSafe) {
  ScopedTestHwnd window;
  ASSERT_NE(nullptr, window.hwnd());

  auto root_model = std::make_unique<ui::SimpleMenuModel>(nullptr);
  root_model->AddItem(100, u"Item");

  NativeMenuWin native_menu(root_model.get(), window.hwnd());
  native_menu.Rebuild(nullptr);

  root_model.reset();
  native_menu.UpdateStates();
  native_menu.Rebuild(nullptr);
}

}  // namespace views
