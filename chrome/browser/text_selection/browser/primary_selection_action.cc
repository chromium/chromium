// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/primary_selection_action.h"

#include <optional>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace text_selection {

std::optional<SelectionAction> BuildPrimarySelectionAction(
    tabs::TabInterface& tab,
    const ClassifiedSelection& selection) {
  Profile* profile = tab.GetProfile();
  if (!profile || profile->ShutdownStarted()) {
    return std::nullopt;
  }
  TextSelectionService* service =
      TextSelectionServiceFactory::GetForProfile(profile);
  if (!service) {
    return std::nullopt;
  }
  return service->BuildPrimaryAction(tab, selection);
}

void ExecutePrimarySelectionAction(tabs::TabInterface& tab,
                                   content::RenderFrameHost& source_frame,
                                   const ClassifiedSelection& selection) {
  content::WebContents* web_contents = tab.GetContents();
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return;
  }
  content::RenderFrameHost* primary_rfh = web_contents->GetPrimaryMainFrame();
  if (!primary_rfh || !primary_rfh->IsActive() || !source_frame.IsActive() ||
      &source_frame.GetPage() != &primary_rfh->GetPage()) {
    return;
  }
  std::optional<SelectionAction> action =
      BuildPrimarySelectionAction(tab, selection);
  if (!action.has_value()) {
    return;
  }
  action->provider->ExecuteAction(tab, source_frame, selection);
}

}  // namespace text_selection
