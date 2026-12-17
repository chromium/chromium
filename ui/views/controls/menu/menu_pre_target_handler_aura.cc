// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_pre_target_handler_aura.h"

#include <memory>

#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/window_util.h"
#include "ui/wm/public/activation_client.h"

namespace views {

namespace {

aura::Window* GetOwnerRootWindow(views::Widget* owner) {
  return owner ? owner->GetNativeWindow()->GetRootWindow() : nullptr;
}

}  // namespace

MenuPreTargetHandlerAura::MenuPreTargetHandlerAura(MenuController* controller,
                                                   Widget* owner)
    : controller_(controller), root_(GetOwnerRootWindow(owner)) {
  if (root_) {
    wm::GetActivationClient(root_)->AddObserver(this);
    root_->AddObserver(this);
  } else {
    // This should only happen in cases like when context menus are shown for
    // Windows OS system tray items and there is no parent window.
  }
  aura::Env::GetInstance()->AddPreTargetHandler(
      this, ui::EventTarget::Priority::kSystem);
}

MenuPreTargetHandlerAura::~MenuPreTargetHandlerAura() {
  aura::Env::GetInstance()->RemovePreTargetHandler(this);
  Cleanup();
}

void MenuPreTargetHandlerAura::OnWindowActivated(
    wm::ActivationChangeObserver::ActivationReason reason,
    aura::Window* gained_active,
    aura::Window* lost_active) {
  if (!controller_->drag_in_progress()) {
    controller_->Cancel(MenuController::ExitType::kAll);
  }
}

void MenuPreTargetHandlerAura::OnWindowDestroying(aura::Window* window) {
  Cleanup();
}

void MenuPreTargetHandlerAura::OnCancelMode(ui::CancelModeEvent* event) {
  controller_->Cancel(MenuController::ExitType::kAll);
}

void MenuPreTargetHandlerAura::OnKeyEvent(ui::KeyEvent* event) {
  // Fully exit the menu, if the key event is supposed to perform some task.
  if (ShouldCancelMenuForEvent(*event)) {
    controller_->Cancel(MenuController::ExitType::kAll);
    return;
  }
  // A key event targeting a window other than the menu's owner or the menu
  // itself (e.g. another browser window the user is typing into) is not meant
  // for the menu. Exit the menu and let the event reach its target instead of
  // consuming it.
  if (IsKeyEventForOtherWindow(*event)) {
    controller_->Cancel(MenuController::ExitType::kAll);
    return;
  }
  controller_->OnWillDispatchKeyEvent(event);
}

bool MenuPreTargetHandlerAura::IsKeyEventForOtherWindow(
    const ui::KeyEvent& event) {
  // Like activation changes, key events are left alone during a drag.
  if (controller_->drag_in_progress()) {
    return false;
  }
  const auto* target = static_cast<const aura::Window*>(event.target());
  if (!target) {
    return false;
  }

  // Menus without an owner (e.g. Windows system tray menus or the ChromeOS
  // clipboard history menu) are shown by browser or system UI, not on behalf of
  // web content, and may need key events for other windows: on ChromeOS, menu
  // windows can't be activated, so keyboard focus stays in the window where the
  // menu was opened.
  Widget* const owner = controller_->owner();
  if (!owner) {
    return false;
  }

  // Key events can be targeted at a menu's own window, e.g. when the platform
  // gives keyboard focus to the menu. On desktop Aura, the event may also
  // target the root window hosting the menu.
  for (Widget* widget : controller_->GetMenuHostWidgets()) {
    const aura::Window* menu_window = widget->GetNativeWindow();
    if (menu_window && (menu_window->Contains(target) ||
                        target == menu_window->GetRootWindow())) {
      return false;
    }
  }

  // If neither the owner nor its primary window can be activated (e.g. for the
  // ChromeOS shelf, or a bubble anchored to it), keyboard focus is always in
  // some other window, so the menu legitimately handles key events targeting
  // other windows. A non-activatable owner with an activatable primary window
  // (e.g. a non-activatable bubble anchored to a browser window) leaves focus
  // in that primary window, which is checked below.
  Widget* const primary_window = owner->GetPrimaryWindowWidget();
  auto can_activate = [](Widget* widget) {
    Widget* const top_level = widget ? widget->GetTopLevelWidget() : nullptr;
    return top_level && top_level->CanActivate();
  };
  if (!can_activate(owner) && !can_activate(primary_window)) {
    return false;
  }

  // Key events targeting the owner, or the primary window of an owner such as
  // a bubble, are meant for the menu.
  for (Widget* widget : {owner, primary_window}) {
    const aura::Window* window = widget ? widget->GetNativeWindow() : nullptr;
    if (window && IsInSameTopLevelWindow(window, target)) {
      return false;
    }
  }
  return true;
}

// static
bool MenuPreTargetHandlerAura::IsInSameTopLevelWindow(
    const aura::Window* window1,
    const aura::Window* window2) {
  // On desktop Aura every top-level window has its own root window. On Ash,
  // windows on different displays have different root windows.
  if (window1->GetRootWindow() != window2->GetRootWindow()) {
    return false;
  }
  // Windows sharing a root window (e.g. on Ash) are compared by their
  // top-level windows. If either top-level window can't be determined (e.g.
  // for a root window), assume they're the same rather than closing the menu.
  const aura::Window* top_level1 = wm::GetToplevelWindow(window1);
  const aura::Window* top_level2 = wm::GetToplevelWindow(window2);
  return !top_level1 || !top_level2 || top_level1 == top_level2;
}

bool MenuPreTargetHandlerAura::ShouldCancelMenuForEvent(
    const ui::KeyEvent& event) {
  const ui::KeyboardCode key_code = event.key_code();
  switch (key_code) {
    case ui::VKEY_ESCAPE:
      // Fully exit the menu when Shift-Esc is pressed because it is
      // supposed to open the Task Manager on Windows and Linux
      if (event.IsShiftDown()) {
        return true;
      }
      break;
    case ui::VKEY_J:
      // Fully exit the menu when Ctrl+J is pressed because it is supposed
      // to open the downloads page on Windows and Linux.
      if (event.IsControlDown()) {
        return true;
      }
      break;
    case ui::VKEY_H:
    case ui::VKEY_R:
    case ui::VKEY_N:
    case ui::VKEY_T:
    case ui::VKEY_P:
    case ui::VKEY_S:
    case ui::VKEY_D:
      // Fully exit the menu when:
      // Ctrl+H is pressed because it is supposed to open the history page.
      // Ctrl+R is pressed because it is supposed to reload the current page.
      // Ctrl+N/Ctrl+Shift+N is pressed because it is supposed to open the
      // new window/new incognito window.
      // Ctrl+T is pressed because it is supposed to open the new tab.
      // Ctrl+P is pressed because it is supposed to print the current page.
      // Ctrl+S is pressed because it is supposed to save the current web page.
      // Ctrl+D/Ctrl+Shift+D is pressed because it is supposed to bookmark the
      // current page/all pages.
      if (event.IsControlDown()) {
        return true;
      }
      break;
    case ui::VKEY_B:
    case ui::VKEY_O:
      // Ctrl+Shift+B is pressed because it is supposed to show or hide
      // bookmark bar.
      // Ctrl+Shift+O is pressed because it is supposed to open bookmark
      // manager.
      if (event.IsControlDown() && event.IsShiftDown()) {
        return true;
      }
      break;
    default:
      break;
  }
  return false;
}

void MenuPreTargetHandlerAura::Cleanup() {
  if (!root_) {
    return;
  }
  // The ActivationClient may have been destroyed by the time we get here.
  wm::ActivationClient* client = wm::GetActivationClient(root_);
  if (client) {
    client->RemoveObserver(this);
  }
  root_->RemoveObserver(this);
  root_ = nullptr;
}

// static
std::unique_ptr<MenuPreTargetHandler> MenuPreTargetHandler::Create(
    MenuController* controller,
    Widget* owner) {
  return std::make_unique<MenuPreTargetHandlerAura>(controller, owner);
}

}  // namespace views
