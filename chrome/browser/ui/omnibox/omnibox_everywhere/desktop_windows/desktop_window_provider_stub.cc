// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_provider.h"

namespace omnibox_everywhere {
namespace desktop_window_provider {

DesktopWindowSnapshot ListWindows() {
  return DesktopWindowSnapshot();
}

base::expected<CurrentWindow, WindowUnavailable> GetCurrentWindow(WindowId id) {
  return base::unexpected(WindowUnavailable::kClosed);
}

gfx::Rect ToScreenDips(const gfx::Rect& native_bounds) {
  return native_bounds;
}

}  // namespace desktop_window_provider
}  // namespace omnibox_everywhere
