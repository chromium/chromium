// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_CONTEXT_MENU_DELEGATE_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_CONTEXT_MENU_DELEGATE_H_

#include "ui/base/mojom/menu_source_type.mojom-forward.h"

namespace actions {
class BaseAction;
}  // namespace actions

namespace gfx {
class Point;
}  // namespace gfx

namespace views {
class Widget;
}  // namespace views

// Delegate interface for showing context menus on action items within
// ActionAppMenu. Dynamic menus can implement this interface and attach it to
// the root action of their submenu via
// `AppMenuActionItem::kContextMenuDelegateKey`.
class AppMenuContextMenuDelegate {
 public:
  virtual ~AppMenuContextMenuDelegate() = default;

  virtual bool ShowContextMenu(actions::BaseAction* action,
                               views::Widget* parent_widget,
                               const gfx::Point& p,
                               ui::mojom::MenuSourceType source_type) = 0;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_APP_MENU_CONTEXT_MENU_DELEGATE_H_
