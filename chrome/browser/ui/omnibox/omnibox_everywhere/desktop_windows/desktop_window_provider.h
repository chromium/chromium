// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_PROVIDER_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_PROVIDER_H_

#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "ui/gfx/geometry/rect.h"

namespace base {
class SequencedTaskRunner;
}

// Platform implementation of DesktopWindowService. One implementation file per
// platform.
namespace omnibox_everywhere {
namespace desktop_window_provider {

scoped_refptr<base::SequencedTaskRunner> CreateTaskRunner();

// Run on the task runner. Bounds are in native screen coordinates and
// `display_id` is unset; the service fills both in on the UI thread.
DesktopWindowSnapshot ListWindows();
base::expected<CurrentWindow, WindowUnavailable> GetCurrentWindow(WindowId id);

// Converts native screen coordinates to screen DIPs. UI thread only.
gfx::Rect ToScreenDips(const gfx::Rect& native_bounds);

}  // namespace desktop_window_provider
}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_PROVIDER_H_
