// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_VIEWS_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"

namespace aura {
class Window;
}

namespace content {
class WebContents;
}

namespace gfx {
class Point;
class Rect;
}

namespace views {
class Widget;
}

namespace ui {
class AcceleratorProvider;
}

class RenderViewContextMenuViews : public RenderViewContextMenu {
 public:
  RenderViewContextMenuViews(const RenderViewContextMenuViews&) = delete;
  RenderViewContextMenuViews& operator=(const RenderViewContextMenuViews&) =
      delete;

  ~RenderViewContextMenuViews() override;

  // Factory function to create an instance.
  static std::unique_ptr<RenderViewContextMenuViews> Create(
      content::RenderFrameHost& render_frame_host,
      const content::ContextMenuParams& params,
      bool is_paste_enabled,
      bool is_paste_and_match_style_enabled);

  void RunMenuAt(views::Widget* parent,
                 const gfx::Point& point,
                 ui::mojom::MenuSourceType type);

  void ExecuteCommand(int command_id, int event_flags) override;

  // RenderViewContextMenuBase implementation.
  void Show() override;

 protected:
  RenderViewContextMenuViews(content::RenderFrameHost& render_frame_host,
                             const content::ContextMenuParams& params,
                             bool is_paste_enabled,
                             bool is_paste_and_match_style_enabled);

  // RenderViewContextMenu implementation.
  void AppendPlatformEditableItems() override;
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override;
  bool IsCommandIdChecked(int command_id) const override;
  bool IsCommandIdEnabled(int command_id) const override;

 private:
  class SubmenuViewObserver;

  // Gets the AcceleratorProvider for the browser. May be null.
  ui::AcceleratorProvider* GetBrowserAcceleratorProvider() const;

  aura::Window* GetActiveNativeView();
  views::Widget* GetTopLevelWidget();

  // Returns true if `bounds_in_screen` intersects an active permission prompt,
  // or if the WebContents cannot be resolved.
  bool IntersectsPermissionPrompt(const gfx::Rect& bounds_in_screen) const;

  // Posts Cancel() to the current task runner so re-entrant Views callbacks
  // can unwind before MenuHost teardown runs.
  void PostCancel();

  void OnSubmenuViewBoundsChanged(const gfx::Rect& new_bounds_in_screen);
  void OnSubmenuClosed();

  // Model for the BiDi input submenu.
  ui::SimpleMenuModel bidi_submenu_model_;

  base::WeakPtr<content::WebContents> web_contents_;

  // View observer of the submenu view and widget. SubmenuViewObserver is used
  // to observe bounds changes.
  std::unique_ptr<SubmenuViewObserver> submenu_view_observer_;

  base::WeakPtrFactory<RenderViewContextMenuViews> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_VIEWS_H_
