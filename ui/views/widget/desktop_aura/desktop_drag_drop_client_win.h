// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_WIDGET_DESKTOP_AURA_DESKTOP_DRAG_DROP_CLIENT_WIN_H_
#define UI_VIEWS_WIDGET_DESKTOP_AURA_DESKTOP_DRAG_DROP_CLIENT_WIN_H_

#include <wrl/client.h>

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/views/views_export.h"

namespace aura {
namespace client {
class DragDropClientObserver;
}
}  // namespace aura

namespace ui {
class DragSourceWin;
}

namespace views {
class DesktopDropTargetWin;
class DesktopWindowTreeHostWin;

class VIEWS_EXPORT DesktopDragDropClientWin
    : public aura::client::DragDropClient {
 public:
  DesktopDragDropClientWin(aura::Window* root_window,
                           HWND window,
                           DesktopWindowTreeHostWin* desktop_host);

  DesktopDragDropClientWin(const DesktopDragDropClientWin&) = delete;
  DesktopDragDropClientWin& operator=(const DesktopDragDropClientWin&) = delete;

  ~DesktopDragDropClientWin() override;

  // Called by window-move entry points (such as pre-threshold draggable-region
  // click-holds) so that a renderer-initiated data drag cannot start while the
  // user is moving a window. Suppression lasts until the returned runner is
  // destroyed. Scopes may be nested and destroyed in any order. See
  // StartDragAndDrop.
  [[nodiscard]] static base::ScopedClosureRunner ScopedSuppressForWindowMove();

  // Returns true if an OLE drag-and-drop loop is currently active on this
  // thread.
  static bool IsDragInProgress();

  // Returns true if a drag is in progress or data drags are currently
  // suppressed by a ScopedSuppressForWindowMove() scope.
  static bool IsDragInProgressOrSuppressedForTesting();

  // Forces `IsDragInProgress()` to return true until the returned runner is
  // destroyed so tests can verify thread-wide OLE drag checks without entering
  // `::DoDragDrop()`.
  [[nodiscard]] static base::ScopedClosureRunner
  ScopedDragInProgressForTesting();

  // Overridden from aura::client::DragDropClient:
  ui::mojom::DragOperation StartDragAndDrop(
      std::unique_ptr<ui::OSExchangeData> data,
      aura::Window* root_window,
      aura::Window* source_window,
      const gfx::Point& screen_location,
      int allowed_operations,
      ui::mojom::DragEventSource source) override;
  void DragCancel() override;
  bool IsDragDropInProgress() override;
  void AddObserver(aura::client::DragDropClientObserver* observer) override;
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override;

  void OnNativeWidgetDestroying(HWND window);

  base::WeakPtr<DesktopDragDropClientWin> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  Microsoft::WRL::ComPtr<ui::DragSourceWin> drag_source_;

  scoped_refptr<DesktopDropTargetWin> drop_target_;

  // |this| will get deleted when DesktopNativeWidgetAura is notified that the
  // DesktopWindowTreeHost is being destroyed. So desktop_host_ should outlive
  // |this|.
  raw_ptr<DesktopWindowTreeHostWin> desktop_host_ = nullptr;

  base::ObserverList<aura::client::DragDropClientObserver>::Unchecked
      observers_;

  base::WeakPtrFactory<DesktopDragDropClientWin> weak_factory_{this};
};

}  // namespace views

#endif  // UI_VIEWS_WIDGET_DESKTOP_AURA_DESKTOP_DRAG_DROP_CLIENT_WIN_H_
