// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PRINTING_BROWSER_PRINT_ATTRIBUTION_H_
#define COMPONENTS_PRINTING_BROWSER_PRINT_ATTRIBUTION_H_

namespace content {
class WebContents;
}

namespace tabs {
class TabInterface;
}

namespace printing {

// Associates `non_tab_contents` with `tab` for the lifetime of
// `non_tab_contents`, so that printing `non_tab_contents` (such as computing
// the footer URL) can be attributed to `tab`. May be called at most once per
// `non_tab_contents`. `non_tab_contents` must not be a tab itself.
void SetPrintAttributionTab(content::WebContents& non_tab_contents,
                            tabs::TabInterface& tab);

// Returns the `WebContents` to attribute printing to for `contents`: if
// `SetPrintAttributionTab()` was called for `contents`, returns that tab's
// current `WebContents`, or null if the tab has been destroyed or has no
// `WebContents`; otherwise returns `&contents`.
content::WebContents* GetPrintAttributionContents(
    content::WebContents& contents);

}  // namespace printing

#endif  // COMPONENTS_PRINTING_BROWSER_PRINT_ATTRIBUTION_H_
