// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_SERVICE_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_SERVICE_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "base/types/strong_alias.h"
#include "content/public/browser/desktop_media_id.h"
#include "ui/display/types/display_constants.h"
#include "ui/gfx/geometry/rect.h"

namespace base {
class SequencedTaskRunner;
}

namespace omnibox_everywhere {

// Identifies the app that owns a window. Consumers may only compare, hash and
// use it as a map key. It contains user data (e.g. exe paths), so it must
// never be logged or recorded in metrics.
using AppId = base::StrongAlias<class AppIdTag, std::string>;

// Identifies a top-level desktop window: the HWND on Windows, the CGWindowID
// on Mac. Never send it to a renderer. The same window gets the same ID in
// every snapshot.
using WindowId = base::StrongAlias<class WindowIdTag, uint64_t>;

struct WindowInfo {
  WindowId id;
  AppId app_id;
  // Windows only.
  std::optional<std::u16string> title;
  // Screen DIPs.
  gfx::Rect bounds;
  // The display containing most of the window.
  int64_t display_id = display::kInvalidDisplayId;
  // Owned by this Chrome process.
  bool is_chrome = false;
};

struct DesktopWindowSnapshot {
  DesktopWindowSnapshot();
  DesktopWindowSnapshot(DesktopWindowSnapshot&&);
  DesktopWindowSnapshot& operator=(DesktopWindowSnapshot&&);
  ~DesktopWindowSnapshot();

  // Visible app windows on the current desktop, front to back.
  std::vector<WindowInfo> windows;
};

enum class WindowUnavailable {
  // The window closed.
  kClosed,
  // The window still exists, but is minimized or on another desktop.
  kNotVisible,
};

struct CurrentWindow {
  content::DesktopMediaID media_id;
  // Screen DIPs.
  gfx::Rect bounds;
  int64_t display_id = display::kInvalidDisplayId;
};

// Lists the user's open desktop windows. Requests run in order on one
// background sequence and reply on the calling sequence. There is no cancel
// API: callers bind replies to a weak pointer and drop stale results.
class DesktopWindowService {
 public:
  using SnapshotCallback = base::OnceCallback<void(DesktopWindowSnapshot)>;
  using CurrentWindowCallback = base::OnceCallback<void(
      base::expected<CurrentWindow, WindowUnavailable>)>;

  DesktopWindowService();
  DesktopWindowService(const DesktopWindowService&) = delete;
  DesktopWindowService& operator=(const DesktopWindowService&) = delete;
  ~DesktopWindowService();

  void GetSnapshot(SnapshotCallback callback);

  // Re-checks `id` right before acting on it, and returns its current
  // geometry.
  void GetCurrentWindow(WindowId id, CurrentWindowCallback callback);

 private:
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_DESKTOP_WINDOW_SERVICE_H_
