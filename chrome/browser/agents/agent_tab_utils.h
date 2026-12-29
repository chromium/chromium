// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TAB_UTILS_H_
#define CHROME_BROWSER_AGENTS_AGENT_TAB_UTILS_H_

#include <memory>
#include <optional>

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace agents {

// Returns whether `window` is a non-closing window of `expected_type` belonging
// to `profile` with an editable tab strip.
bool IsEligibleWindowOfType(const Profile* profile,
                            const BrowserWindowInterface* window,
                            BrowserWindowInterface::Type expected_type);

// Closes any DevTools window currently inspecting `web_contents`.
void CloseDevToolsForWebContents(content::WebContents* web_contents);

// Inserts `web_contents` into `target_window`'s tab strip at `index` (clamped
// to `[0, count()]`, or appended when unset), optionally activating it, and
// returns the resulting tab.
tabs::TabInterface* InsertWebContentsAsTab(
    BrowserWindowInterface* target_window,
    std::unique_ptr<content::WebContents> web_contents,
    std::optional<int> index,
    bool active);

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TAB_UTILS_H_
