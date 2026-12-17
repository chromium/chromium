// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_results_panel_router.h"

#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_overlay_side_panel_coordinator.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"

namespace {

contextual_tasks::ContextualTasksUiService* GetContextualTasksUiService(
    Profile* profile) {
  return contextual_tasks::ContextualTasksUiServiceFactory::
      GetForBrowserContext(profile);
}
}  // namespace

namespace lens {

LensResultsPanelRouter::LensResultsPanelRouter(
    Profile* profile,
    LensSearchController* lens_search_controller)
    : lens_search_controller_(lens_search_controller), profile_(profile) {}

LensResultsPanelRouter::~LensResultsPanelRouter() = default;

bool LensResultsPanelRouter::IsEntryShowing() {
  return SidePanelUI::From(tab_interface()->GetBrowserWindowInterface())
      ->IsSidePanelEntryShowing(
          SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
}

SidePanelType LensResultsPanelRouter::GetPanelType() const {
  return SidePanelType::kToolbar;
}

void LensResultsPanelRouter::FocusSearchbox() {
  lens_side_panel_coordinator()->FocusSearchbox();
}

void LensResultsPanelRouter::OnOverlayShown() {
  if (auto* service = GetContextualTasksUiService(profile_)) {
    service->OnLensOverlayStateChanged(
        lens_search_controller_->GetTabInterface()->GetBrowserWindowInterface(),
        /*is_showing=*/true, lens_search_controller_->invocation_source());
  }
}

void LensResultsPanelRouter::OnOverlayHidden() {
  if (auto* service = GetContextualTasksUiService(profile_)) {
    service->OnLensOverlayStateChanged(
        lens_search_controller_->GetTabInterface()->GetBrowserWindowInterface(),
        /*is_showing=*/false, lens_search_controller_->invocation_source());
  }
}

}  // namespace lens
