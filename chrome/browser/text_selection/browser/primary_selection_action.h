// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_

#include <optional>

#include "chrome/browser/text_selection/browser/selection_action_provider.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

struct ClassifiedSelection;

// Resolves the highest-priority enabled `SelectionAction` for `selection` in
// `tab`, or returns `std::nullopt` if the profile is shutting down, the
// service is unavailable, or no provider produces an action.
std::optional<SelectionAction> BuildPrimarySelectionAction(
    tabs::TabInterface& tab,
    const ClassifiedSelection& selection);

// Executes the primary action for `selection` originating from `source_frame`
// in `tab`, or does nothing if the tab, WebContents, active primary page,
// profile, service, or matching provider is unavailable.
void ExecutePrimarySelectionAction(tabs::TabInterface& tab,
                                   content::RenderFrameHost& source_frame,
                                   const ClassifiedSelection& selection);

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_
