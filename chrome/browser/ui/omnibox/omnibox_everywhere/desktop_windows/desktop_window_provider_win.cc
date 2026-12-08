// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_provider.h"

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process_handle.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/win/window_enumerator.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "content/public/browser/desktop_media_id.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/utf16_indexing.h"
#include "ui/gfx/win/hwnd_util.h"

namespace omnibox_everywhere {
namespace desktop_window_provider {

namespace {

// Returns the top-level windows, front to back.
std::vector<HWND> GetTopLevelWindows() {
  std::vector<HWND> hwnds;
  base::win::EnumerateTopLevelWindows(base::BindRepeating(
      [](std::vector<HWND>* hwnds, HWND hwnd) {
        hwnds->push_back(hwnd);
        return false;
      },
      &hwnds));
  return hwnds;
}

WindowId IdFromHwnd(HWND hwnd) {
  return WindowId(reinterpret_cast<uintptr_t>(hwnd));
}

HWND HwndFromId(WindowId id) {
  return reinterpret_cast<HWND>(base::checked_cast<uintptr_t>(id.value()));
}

// Returns the bounds of a window the user can see: shown, not minimized and
// not cloaked (windows on other virtual desktops are cloaked). Skips windows
// that clicks pass through and fully transparent layered windows.
std::optional<gfx::Rect> GetVisibleBounds(HWND hwnd) {
  if (!::IsWindowVisible(hwnd) || ::IsIconic(hwnd) ||
      gfx::IsWindowCloaked(hwnd)) {
    return std::nullopt;
  }
  const LONG ex_style = ::GetWindowLong(hwnd, GWL_EXSTYLE);
  if (ex_style & WS_EX_TRANSPARENT) {
    return std::nullopt;
  }
  BYTE alpha = 0;
  DWORD flags = 0;
  if ((ex_style & WS_EX_LAYERED) &&
      ::GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) &&
      (flags & LWA_ALPHA) && alpha == 0) {
    return std::nullopt;
  }
  RECT rect;
  if (!::GetWindowRect(hwnd, &rect) || ::IsRectEmpty(&rect)) {
    return std::nullopt;
  }
  gfx::Rect bounds(rect);
  // A maximized window's resize borders extend past the screen edges, so fit
  // it to the work area.
  if (::IsZoomed(hwnd) && (::GetWindowLong(hwnd, GWL_STYLE) & WS_THICKFRAME)) {
    MONITORINFO monitor_info = {.cbSize = sizeof(monitor_info)};
    if (::GetMonitorInfo(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST),
                         &monitor_info)) {
      bounds.AdjustToFit(gfx::Rect(monitor_info.rcWork));
    }
  }
  return bounds;
}

// Applies the Alt+Tab rule: keeps windows with `WS_EX_APPWINDOW`, and unowned
// windows that aren't tool windows. Skips windows that can't be activated, the
// shell's taskbar and Start button, and the desktop.
bool IsAppWindow(HWND hwnd) {
  const LONG ex_style = ::GetWindowLong(hwnd, GWL_EXSTYLE);
  if (ex_style & WS_EX_NOACTIVATE) {
    return false;
  }
  if (!(ex_style & WS_EX_APPWINDOW) &&
      (::GetWindow(hwnd, GW_OWNER) || (ex_style & WS_EX_TOOLWINDOW))) {
    return false;
  }
  return !base::win::IsShellWindow(hwnd) && hwnd != ::GetShellWindow();
}

// Returns `std::nullopt` if the window has no title.
std::optional<std::u16string> GetTitle(HWND hwnd) {
  constexpr size_t kMaxTitleLength = 256;
  std::u16string title =
      base::WideToUTF16(base::win::GetWindowTextString(hwnd));
  if (title.empty()) {
    return std::nullopt;
  }
  if (title.size() > kMaxTitleLength) {
    // Don't split a character that takes two UTF-16 units (e.g. an emoji).
    title.resize(gfx::IsValidCodePointIndex(title, kMaxTitleLength)
                     ? kMaxTitleLength
                     : kMaxTitleLength - 1);
  }
  return title;
}

// Returns `base::kNullProcessId` if the window was destroyed.
base::ProcessId GetWindowProcessId(HWND hwnd) {
  DWORD pid = 0;
  return ::GetWindowThreadProcessId(hwnd, &pid) ? pid : base::kNullProcessId;
}

}  // namespace

DesktopWindowSnapshot ListWindows() {
  const base::ProcessId chrome_pid = base::GetCurrentProcId();
  DesktopWindowSnapshot snapshot;
  for (HWND hwnd : GetTopLevelWindows()) {
    std::optional<gfx::Rect> bounds = GetVisibleBounds(hwnd);
    if (!bounds || !IsAppWindow(hwnd)) {
      continue;
    }
    // A window closed after the checks above would pass them with empty
    // values, so skip it.
    const base::ProcessId pid = GetWindowProcessId(hwnd);
    if (pid == base::kNullProcessId) {
      continue;
    }
    const bool is_chrome = pid == chrome_pid;
    snapshot.windows.push_back({
        .id = IdFromHwnd(hwnd),
        // Reading the title of our own window sends a message to the UI
        // thread, so skip it.
        .title = is_chrome ? std::nullopt : GetTitle(hwnd),
        .bounds = *bounds,
        .is_chrome = is_chrome,
    });
  }
  return snapshot;
}

base::expected<CurrentWindow, WindowUnavailable> GetCurrentWindow(WindowId id) {
  HWND hwnd = HwndFromId(id);
  std::optional<gfx::Rect> bounds = GetVisibleBounds(hwnd);
  if (!bounds || !IsAppWindow(hwnd)) {
    return base::unexpected(::IsWindow(hwnd) ? WindowUnavailable::kNotVisible
                                             : WindowUnavailable::kClosed);
  }
  return CurrentWindow{
      .media_id = content::DesktopMediaID(
          content::DesktopMediaID::TYPE_WINDOW,
          reinterpret_cast<content::DesktopMediaID::Id>(hwnd)),
      .bounds = *bounds,
  };
}

gfx::Rect ToScreenDips(const gfx::Rect& native_bounds) {
  display::Screen* screen = display::Screen::Get();
  return screen ? screen->ScreenToDIPRectInWindow(gfx::NativeWindow(),
                                                  native_bounds)
                : native_bounds;
}

}  // namespace desktop_window_provider
}  // namespace omnibox_everywhere
