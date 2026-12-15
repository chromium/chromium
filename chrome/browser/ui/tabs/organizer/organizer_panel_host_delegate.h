// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_HOST_DELEGATE_H_
#define CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_HOST_DELEGATE_H_

#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_host.h"

namespace content {
class WebContents;
}  // namespace content

// Abstract host delegate implemented by the window hosting the Organizer Panel
// (either the default Views `PanelViewManager` or a non-Views host such as
// `WebUIBrowserWindow`). Decouples `OrganizerPanelController` from
// `BrowserElementsViews`-based view lookups so non-Views browser windows can
// host the controller's `WebContents` directly.
class OrganizerPanelHostDelegate {
 public:
  virtual ~OrganizerPanelHostDelegate() = default;

  // Returns the location where the organizer panel is currently hosted.
  virtual OrganizerPanelLocation GetCurrentLocation() const = 0;

  // Updates the panel's host to match `preferred_location` (for example after
  // switching between horizontal and vertical tabs or changing vertical tab
  // strip collapse/expand-on-hover state). Returns true if the hosted location
  // changed.
  virtual bool UpdateHostLocation(
      OrganizerPanelLocation preferred_location) = 0;

  // Returns true if the host is currently ready to attach and present the
  // organizer panel's `WebContents`.
  virtual bool CanAttachWebContents() const = 0;

  // Attaches `web_contents` to the host for presentation, or detaches when
  // `web_contents` is null.
  virtual void AttachWebContents(content::WebContents* web_contents) = 0;
};

#endif  // CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_HOST_DELEGATE_H_
