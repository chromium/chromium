// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"

#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "ui/gfx/geometry/size.h"

namespace contextual_tasks {

void ContextualTasksPanelController::CloseAllForLockedFullscreen() {}

bool ContextualTasksPanelController::IsOnboardingTooltipVisible() const {
  return false;
}

bool ContextualTasksPanelController::IsShowingLensResults() const {
  return false;
}

gfx::Size ContextualTasksPanelController::GetContentViewportSize() const {
  return gfx::Size();
}

void ContextualTasksPanelHost::SetErrorPageVisible(bool visible) {}

bool ContextualTasksPanelHost::IsErrorPageVisible() const {
  return false;
}

gfx::Size ContextualTasksPanelHost::GetContentViewportSize() const {
  return gfx::Size();
}

}  // namespace contextual_tasks
