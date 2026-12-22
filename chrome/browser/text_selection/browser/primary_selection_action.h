// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_

namespace content {
class RenderFrameHost;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

struct ClassifiedSelection;

// Executes the primary action for `selection` originating from `source_frame`
// in `tab`, or does nothing if the tab, WebContents, active primary page,
// profile, service, or matching provider is unavailable.
void ExecutePrimarySelectionAction(tabs::TabInterface& tab,
                                   content::RenderFrameHost& source_frame,
                                   const ClassifiedSelection& selection);

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_PRIMARY_SELECTION_ACTION_H_
