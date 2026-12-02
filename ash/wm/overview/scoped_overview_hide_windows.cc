// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/wm/overview/scoped_overview_hide_windows.h"

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tracker.h"

namespace ash {

ScopedOverviewHideWindows::ScopedOverviewHideWindows(
    const std::vector<raw_ptr<aura::Window, DanglingUntriaged>>& windows,
    bool force_hidden)
    : force_hidden_(force_hidden) {
  aura::WindowTracker tracker(windows);
  while (!tracker.windows().empty()) {
    AddWindow(tracker.Pop());
  }
}

ScopedOverviewHideWindows::~ScopedOverviewHideWindows() {
  RemoveAllWindows();
}

bool ScopedOverviewHideWindows::HasWindow(aura::Window* window) const {
  return window_visibility_.contains(window);
}

void ScopedOverviewHideWindows::AddWindow(aura::Window* window) {
  window->AddObserver(this);

  // Stores `TargetVisibility()` in `window_visibility_`, which directly
  // assesses the window's target visibility, regardless of the visibility of
  // its parent's layer.
  window_visibility_.emplace(window, window->TargetVisibility());
  window->Hide();
}

void ScopedOverviewHideWindows::RemoveWindow(aura::Window* window,
                                             bool show_window) {
  auto iter = window_visibility_.find(window);
  CHECK(iter != window_visibility_.end());
  const bool was_visible = iter->second;
  window_visibility_.erase(iter);
  window->RemoveObserver(this);

  // While in the middle of the destructor of `aura::Window`,
  // `OverviewItem::OnWindowDestroying()` might be called before
  // `ScopedOverviewHideWindows::OnWindowDestroying()`. It eventually invokes
  // `OverviewGrid::RemoveItem()`, and finally reaches here. Therefore, we
  // need to check if the hidden window is going to be destroyed.
  if (!window->is_destroying() && was_visible && show_window) {
    window->Show();
  }
}

void ScopedOverviewHideWindows::RemoveAllWindows() {
  // Showing a window may destroy other hidden windows, which removes them from
  // `window_visibility_`, or end the overview session and destroy `this`.
  base::WeakPtr<ScopedOverviewHideWindows> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  while (weak_this && !window_visibility_.empty()) {
    RemoveWindow(window_visibility_.rbegin()->first, /*show_window=*/true);
  }
}

void ScopedOverviewHideWindows::OnWindowDestroying(aura::Window* window) {
  window_visibility_.erase(window);
  window->RemoveObserver(this);
}

void ScopedOverviewHideWindows::OnWindowVisibilityChanged(aura::Window* window,
                                                          bool visible) {
  if (!visible) {
    return;
  }

  // If it's not one of the registered windows, then it must be a child of the
  // registered windows. Early return in this case.
  if (!HasWindow(window)) {
    return;
  }

  // If the window is not forcefully hidden, we remove it from observations.
  // Otherwise, keep it hidden and update the visibility.
  if (!force_hidden_) {
    RemoveWindow(window, visible);
    return;
  }

  // Do not let |window| change to visible during the lifetime of |this|. Also
  // update |window_visibility_| so that we can restore the window visibility
  // correctly.
  window_visibility_[window] = true;
  window->Hide();
}

}  // namespace ash
